// SPDX-License-Identifier: MPL-2.0
// Exercise the actual SlideShow widget with a real PPTX and native Impress renderer.
#include "SlideShow.h"
#include "PptTransition.h"
#include "PptEffectVerification.h"
#include "AnimationPaneModel.h"
#include "../../app/src/tools/filetools/ZipLite.h"
#include <QXmlStreamReader>
#include <QSet>
#include <QApplication>
#include <QAction>
#include <QToolButton>
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QCryptographicHash>
#include <QVariant>
#include <QImage>
#include <QPixmap>
#include <QPointer>
#include <QJsonDocument>
#include <QJsonArray>
#include <QFontDatabase>
#include <iostream>
#include <cstdlib>
#include <filesystem>
#include <cmath>
#include <QThread>
#include <QElapsedTimer>
#include "SimpleEntrance.h"
#include <QPainter>
#include "SlideTransitionPlayback.h"
#include "SlideNavigation.h"
#include "PptxAutomaticPlayback.h"

namespace {
std::filesystem::path pathOf(const QString& path){
#ifdef _WIN32
    return std::filesystem::path(path.toStdWString());
#else
    return std::filesystem::path(path.toStdString());
#endif
}
// Independently check a real PPTX exported by the engine. Older system
// LibreOffice has no PresentationInfo ABI, but must still preserve the effect.
bool verifyFreshFade(const QString& file,int expectedCount,unsigned expectedId=0){
    QString error;const auto entries=ppttransition::slideEntries(file,&error);
    ft::ZipReader zip;QByteArray xml;
    if(entries.isEmpty()||!zip.open(file,&error))return false;
    const auto* entry=zip.find(entries.first());
    if(!entry||!zip.read(*entry,&xml,&error,32LL*1024*1024))return false;
    const QString ns=QStringLiteral("http://schemas.openxmlformats.org/presentationml/2006/main");
    QXmlStreamReader r(xml);QStringList path;QList<unsigned> ids;QSet<unsigned> fadeTargets;
    bool inFade=false,fadeDuration=false;int fadeDepth=0;unsigned fadeTarget=0;int fadeCount=0;
    while(!r.atEnd()){
        r.readNext();
        if(r.isStartElement()){
            const auto n=r.namespaceUri()==ns?r.name().toString():QStringLiteral("!");
            path.append(n);
            if(path.size()==6&&path[1]=="cSld"&&path[2]=="spTree"&&n=="cNvPr")
                ids.append(r.attributes().value("id").toUInt());
            if(path.size()>2&&path[1]=="timing"&&n=="animEffect"&&r.attributes().value("filter")==QLatin1String("fade")&&r.attributes().value("transition")==QLatin1String("in")){
                if(inFade)return false;
                inFade=true;fadeDepth=path.size();fadeDuration=false;fadeTarget=0;++fadeCount;
            }
            if(inFade&&n=="cTn"&&r.attributes().value("dur")==QLatin1String("750"))fadeDuration=true;
            if(inFade&&n=="spTgt")fadeTarget=r.attributes().value("spid").toUInt();
        }else if(r.isEndElement()){
            if(inFade&&path.size()==fadeDepth){
                if(!fadeDuration||!fadeTarget)return false;
                fadeTargets.insert(fadeTarget);inFade=false;
            }
            if(!path.isEmpty())path.removeLast();
        }
    }
    const bool ok=!r.hasError()&&ids.size()==expectedCount&&!ids.isEmpty()&&ids.last()!=0&&
        (!expectedId||ids.last()==expectedId)&&fadeCount==1&&fadeTargets.size()==1&&fadeTargets.contains(ids.last());
    std::cout<<"Fresh PPT XML: shapes="<<ids.size()<<" fadeCount="<<fadeCount<<" target="<<(fadeTargets.isEmpty()?0:*fadeTargets.begin())<<std::endl;
    return ok;
}
void key(QWidget* widget,int code){
    QKeyEvent ev(QEvent::KeyPress,code,Qt::NoModifier);
    QCoreApplication::sendEvent(widget,&ev);
    QApplication::processEvents();
}
// Exercise the real menu action connections, not only the keyboard path.
bool presenterAction(QWidget* widget,int code){
    auto* button=widget->findChild<QToolButton*>("PptPresenterControls");
    auto* action=button?button->findChild<QAction*>(QStringLiteral("PptPresenterAction_%1").arg(code)):nullptr;
    if(!action||!action->isEnabled())return false;
    action->trigger();QApplication::processEvents();return true;
}
int bluePixels(const QImage& img){
    int count=0;
    for(int y=0;y<img.height();++y)for(int x=0;x<img.width();++x){
        const auto c=img.pixelColor(x,y);
        if(c.blue()>120&&c.blue()>c.red()+55&&c.blue()>c.green()+35)++count;
    }
    return count;
}
int redPixels(const QImage& img){
    int count=0;
    for(int y=0;y<img.height();++y)for(int x=0;x<img.width();++x){
        const auto c=img.pixelColor(x,y);
        if(c.red()>120&&c.red()>c.blue()+55&&c.red()>c.green()+35)++count;
    }
    return count;
}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);
    const auto args=app.arguments();
    if(args.size()==5&&args[1]=="--original"){
        // The user's original file stays outside the public repository.
        // This mode exercises the actual QWidget, native layers and timers.
        QTemporaryDir temp;
        if(!temp.isValid()||!QDir().mkpath(args[4]))return 2;
        const auto originalFingerprint=ppttransition::sourceFingerprint(args[3]);
        if(originalFingerprint.size()!=32)return 2;
        const bool exactReference=originalFingerprint==QByteArray::fromHex("508315d8018266f8ec9028d30b4c2a67ce03bc1ad5ff6c13a2bc0ab40eb41b13");
        QString error;ft::ZipReader zip;
        const auto entries=ppttransition::slideEntries(args[3],&error);
        if(entries.size()!=11||!zip.open(args[3],&error))return 2;
        QVector<int> expectedEffects;
        QVector<int> expectedMorph;
        // Inventory explicit text fonts independently of the engine's
        // fallback substitution. A successful animation run alone cannot
        // establish visual fidelity when the user's fonts are missing.
        QHash<QString,QSet<int>> declaredFonts;
        const QString drawingNs=QStringLiteral("http://schemas.openxmlformats.org/drawingml/2006/main");
        int fontSlide=0;
        int totalEffects=0,totalMorph=0;
        for(const auto& entry:entries){
            const auto* item=zip.find(entry);QByteArray xml;
            if(!item||!zip.read(*item,&xml,&error,32LL*1024*1024))return 2;
            ++fontSlide;
            QXmlStreamReader fonts(xml);
            while(!fonts.atEnd()){
                fonts.readNext();
                if(fonts.isDTD())return 2;
                if(!fonts.isStartElement()||fonts.namespaceUri()!=drawingNs||
                   (fonts.name()!=QLatin1String("latin")&&fonts.name()!=QLatin1String("ea")&&fonts.name()!=QLatin1String("cs")))continue;
                const QString family=fonts.attributes().value(QLatin1String("typeface")).toString().trimmed();
                // Theme aliases require theme/layout resolution; do not
                // claim they are installed font family names.
                if(!family.isEmpty()&&!family.startsWith(QLatin1Char('+')))
                    declaredFonts[family].insert(fontSlide);
            }
            if(fonts.hasError())return 2;
            QVector<slideshow::PptxEntrance> plans;
            slideshow::pptxAutomaticEntrances(xml,&plans);
            const auto timing=slideshow::nativeSlideTiming(xml);
            expectedEffects.append(int(plans.size()));expectedMorph.append(timing.morphMs);
            totalEffects+=int(plans.size());if(timing.morphMs>0)++totalMorph;
        }
        {
            QSet<QString> installed;
            for(const auto& family:QFontDatabase::families())installed.insert(family.toCaseFolded());
            QStringList names=declaredFonts.keys();names.sort(Qt::CaseInsensitive);
            QJsonArray declared,missing;
            for(const auto& name:names){
                QList<int> indices=declaredFonts.value(name).values();
                std::sort(indices.begin(),indices.end());
                QJsonArray parts;for(int index:indices)parts.append(index);
                const bool available=installed.contains(name.toCaseFolded());
                declared.append(QJsonObject{{"family",name},{"installed",available},{"slides",parts}});
                if(!available){missing.append(name);std::cerr<<"WARNING missing explicit font: "<<name.toStdString()<<std::endl;}
            }
            bool embedded=false;
            for(const auto& entry:zip.entries())if(entry.name.startsWith(QLatin1String("ppt/fonts/")))embedded=true;
            QJsonObject report{{"explicitFonts",declared},{"missingExplicitFonts",missing},
                {"hasFontParts",embedded},{"allExplicitFontsInstalled",missing.isEmpty()},
                {"scope","Explicit typefaces in slide XML only; inherited theme fonts and actual engine substitutions are not verified."}};
            QFile file(QDir(args[4]).filePath("font-preflight.json"));
            if(!file.open(QIODevice::WriteOnly|QIODevice::Truncate))return 2;
            const auto bytes=QJsonDocument(report).toJson(QJsonDocument::Indented);
            if(file.write(bytes)!=bytes.size())return 2;
        }
        const QVector<int> required{0,1,5,1,0,2,6,0,3,0,0};
        if(expectedEffects!=required||totalEffects!=18||totalMorph!=10){
            std::cerr<<"FAIL original timing decode: entrances="<<totalEffects<<" morph="<<totalMorph<<std::endl;return 1;
        }
        std::string err;
        auto engine=dung::Engine::create(pathOf(args[2]),pathOf(temp.filePath("profile")),pathOf(temp.filePath("work")),&err);
        if(!engine){std::cerr<<err<<std::endl;return 1;}
        auto doc=engine->open(pathOf(args[3]),&err);
        if(!doc||doc->partCount()!=11||!doc->supportsSlideLayers()){
            std::cerr<<"FAIL open original on native Engine V2: "<<err<<std::endl;return 1;
        }
        long w=0,h=0;doc->documentSize(w,h);
        if(w<=0||h<=0)return 1;
        doc->setClientView(512,512,int(w),int(h),0,0,int(w),int(h));
        doc->waitInputIdle(350,4000);
        // A faithful save must never route an unchanged PPTX through the
        // importer/exporter. Verify both explicit save and recovery bytes.
        const auto recovered=temp.filePath("original-recovery.pptx");
        const auto saved=temp.filePath("original-saved.pptx");
        if(!doc->canSaveImportedPptx()||
           !doc->saveRecoveryCopy(pathOf(recovered),&err)||
           ppttransition::sourceFingerprint(recovered)!=originalFingerprint){
            std::cerr<<"FAIL original recovery byte fidelity "<<err<<std::endl;return 1;
        }
        const auto saveResult=doc->saveAs(pathOf(saved),dung::SaveOptions{});
        if(!saveResult.ok||ppttransition::sourceFingerprint(saved)!=originalFingerprint||
           doc->modified()||!doc->canSaveImportedPptx()){
            std::cerr<<"FAIL original saved byte fidelity "<<saveResult.message<<std::endl;return 1;
        }
        // A patched native package may be pending save without an in-memory
        // edit. That state must not disable native Morph rendering.
        if(!doc->setPatchedPresentationOrigin(pathOf(args[3]),"Native PPTX test")||
           !doc->modified()||!doc->importSnapshotCurrent()){
            std::cerr<<"FAIL patched presentation pending save state"<<std::endl;return 1;
        }
        const auto patched=temp.filePath("patched-pending-save.pptx");
        const auto patchedResult=doc->saveAs(pathOf(patched),dung::SaveOptions{});
        if(!patchedResult.ok||doc->modified()||!doc->importSnapshotCurrent()||
           ppttransition::sourceFingerprint(patched)!=originalFingerprint){
            std::cerr<<"FAIL patched presentation byte fidelity "<<patchedResult.message<<std::endl;return 1;
        }
        std::cout<<"PASS unchanged PPTX recovery, save and pending-save byte fidelity"<<std::endl;
        // Edit a real object and text run on an independent copy, reopen it
        // using Engine V2, then verify the saved package and every slide's
        // native timing. Never modify or upload the supplied user deck.
        int editPart=-1;QList<ppttransition::NativeTextRun> runs;
        QList<ppttransition::NativeGeometry> geometry;
        for(int part=1;part<entries.size();++part){
            QByteArray xml;const auto* item=zip.find(entries[part]);
            if(!item||!zip.read(*item,&xml,&error,32LL*1024*1024))return 1;
            if(ppttransition::nativeTextRuns(xml,&runs).ok&&!runs.isEmpty()&&
               ppttransition::nativeGeometry(xml,&geometry).ok&&!geometry.isEmpty()){
                editPart=part;break;
            }
        }
        if(editPart<0){std::cerr<<"FAIL no editable native Morph slide"<<std::endl;return 1;}
        const auto textCopy=temp.filePath("native-edit-text.pptx");
        const auto editCopy=temp.filePath("native-edit-geometry.pptx");
        const QString revised=runs.first().text+QStringLiteral(" QA");
        QList<ppttransition::NativeTextEdit> textEdits{{0,runs.first(),revised}};
        if(runs.size()>1)textEdits.append({int(runs.size())-1,runs.last(),runs.last().text+QStringLiteral(" QA")});
        const auto textResult=ppttransition::createNativeTextBatchCopy(args[3],textCopy,editPart+1,textEdits,originalFingerprint);
        if(!textResult.ok){std::cerr<<"FAIL native text package edit "<<textResult.error.toStdString()<<std::endl;return 1;}
        auto moved=geometry.first();moved.x+=360000;
        const auto moveResult=ppttransition::createNativeGeometryCopy(textCopy,editCopy,editPart+1,geometry.first(),moved,
            ppttransition::sourceFingerprint(textCopy));
        if(!moveResult.ok){std::cerr<<"FAIL native geometry package edit "<<moveResult.error.toStdString()<<std::endl;return 1;}
        // Validate all slide inventories and reversible layer swaps before
        // the engine roundtrip. This covers the reference deck's other
        // object types and ordering, not only the chosen editing slide.
        int checkedLayerSlides=0,checkedLayerObjects=0;
        for(int part=0;part<entries.size();++part){
            QByteArray xml,swapped,restored;
            const auto* entry=zip.find(entries[part]);
            QList<ppttransition::NativeLayer> layers;
            if(!entry||!zip.read(*entry,&xml,&error,32LL*1024*1024)||
               !ppttransition::nativeLayers(xml,&layers).ok||layers.size()<2){
                std::cerr<<"FAIL layer inventory slide "<<part+1<<std::endl;return 1;
            }
            const auto a=layers[0].shapeId,b=layers[1].shapeId;
            if(!ppttransition::patchNativeLayerOrder(xml,a,b,1,&swapped).ok||
               !ppttransition::patchNativeLayerOrder(swapped,a,b,-1,&restored).ok||restored!=xml){
                std::cerr<<"FAIL reversible layer order slide "<<part+1<<std::endl;return 1;
            }
            ++checkedLayerSlides;checkedLayerObjects+=layers.size();
        }
        std::cout<<"PASS all native layer inventories: "<<checkedLayerSlides<<" slides, "
                 <<checkedLayerObjects<<" objects; exact reverse"<<std::endl;
        // Native layer order: move the first object forward, validate
        // the complete reversible package and reopen with Engine V2.
        // This uses the source's real top-level IDs, including groups.
        {
            QByteArray originalXml,reorderedXml,restoredXml;
            const auto* item=zip.find(entries[editPart]);
            QList<ppttransition::NativeLayer> layers,reordered;
            if(!item||!zip.read(*item,&originalXml,&error,32LL*1024*1024)||
               !ppttransition::nativeLayers(originalXml,&layers).ok||layers.size()<2){
                std::cerr<<"FAIL native layer inventory"<<std::endl;return 1;
            }
            const auto first=layers[0].shapeId,second=layers[1].shapeId;
            const auto layerCopy=temp.filePath("native-edit-layer-order.pptx");
            const auto layerResult=ppttransition::createNativeLayerOrderCopy(args[3],layerCopy,editPart+1,first,second,1,originalFingerprint);
            if(!layerResult.ok){
                std::cerr<<"FAIL native layer copy "<<layerResult.error.toStdString()<<std::endl;return 1;
            }
            ft::ZipReader layerZip;
            if(!layerZip.open(layerCopy,&error))return 1;
            for(int part=0;part<entries.size();++part){
                QByteArray before,after;
                const auto* old=zip.find(entries[part]);const auto* now=layerZip.find(entries[part]);
                if(!old||!now||!zip.read(*old,&before,&error,32LL*1024*1024)||
                   !layerZip.read(*now,&after,&error,32LL*1024*1024))return 1;
                if(part==editPart)reorderedXml=after;
                else if(before!=after)return 1;
            }
            if(!ppttransition::nativeLayers(reorderedXml,&reordered).ok||
               reordered.size()!=layers.size()||reordered[0].shapeId!=second||reordered[1].shapeId!=first||
               !ppttransition::patchNativeLayerOrder(reorderedXml,first,second,-1,&restoredXml).ok||restoredXml!=originalXml){
                std::cerr<<"FAIL layer order or exact reverse verification"<<std::endl;return 1;
            }
            auto layered=engine->open(pathOf(layerCopy),&err);
            if(!layered||layered->partCount()!=11||!layered->canSaveImportedPptx())return 1;
            const auto layerSaved=temp.filePath("layer-order-saved.pptx");
            if(!layered->saveAs(pathOf(layerSaved),dung::SaveOptions{}).ok||
               ppttransition::sourceFingerprint(layerSaved)!=ppttransition::sourceFingerprint(layerCopy))return 1;
            layered.reset();
            if(!doc->activateView())return 1;
            std::cout<<"PASS native layer order, exact reverse and Engine V2 save"<<std::endl;
        }
        // Exercise native multi-object alignment on a separate copy first.
        // Use the original object's geometry rather than fabricated bounds.
        QList<ppttransition::NativeGeometry> alignable;
        for(const auto& g:geometry)if(g.rotation%21600000==0)alignable.append(g);
        if(alignable.size()<2){std::cerr<<"FAIL no alignable pair on editable slide"<<std::endl;return 1;}
        QList<ppttransition::NativeGeometryEdit> alignment;
        auto mode=ppttransition::NativeAlignment::Left;
        auto plan=ppttransition::planNativeAlignment(alignable,mode,&alignment);
        if(plan.ok&&alignment.isEmpty()){
            mode=ppttransition::NativeAlignment::Top;
            plan=ppttransition::planNativeAlignment(alignable,mode,&alignment);
        }
        if(!plan.ok||alignment.isEmpty()){
            std::cerr<<"FAIL native alignment plan"<<std::endl;return 1;
        }
        const auto alignmentCopy=temp.filePath("native-edit-alignment.pptx");
        const auto alignmentResult=ppttransition::createNativeGeometryBatchCopy(args[3],alignmentCopy,editPart+1,alignment,originalFingerprint);
        if(!alignmentResult.ok){std::cerr<<"FAIL native alignment "<<alignmentResult.error.toStdString()<<std::endl;return 1;}
        {
            ft::ZipReader alignmentZip;
            if(!alignmentZip.open(alignmentCopy,&error))return 1;
            for(int part=0;part<entries.size();++part){
                QByteArray before,after,expected;
                const auto* a=zip.find(entries[part]);const auto* b=alignmentZip.find(entries[part]);
                if(!a||!b||!zip.read(*a,&before,&error,32LL*1024*1024)||!alignmentZip.read(*b,&after,&error,32LL*1024*1024))return 1;
                if(part==editPart){
                    if(!ppttransition::patchNativeGeometryBatch(before,alignment,&expected).ok||after!=expected)return 1;
                }else if(before!=after)return 1;
            }
            auto aligned=engine->open(pathOf(alignmentCopy),&err);
            if(!aligned||aligned->partCount()!=11||!aligned->canSaveImportedPptx()){
                std::cerr<<"FAIL Engine V2 reopen aligned PPTX"<<std::endl;return 1;
            }
            const auto alignedSaved=temp.filePath("aligned-saved.pptx");
            if(!aligned->saveAs(pathOf(alignedSaved),dung::SaveOptions{}).ok||
               ppttransition::sourceFingerprint(alignedSaved)!=ppttransition::sourceFingerprint(alignmentCopy)){
                std::cerr<<"FAIL aligned PPTX save fidelity"<<std::endl;return 1;
            }
            aligned.reset();
            if(!doc->activateView())return 1;
        }
        std::cout<<"PASS multi-object alignment, exact save and unrelated slides unchanged"<<std::endl;
        // Prefer a slide with several automatic entrances, especially the
        // multi-channel rotation/grow case. Apply timing changes in one copy
        // and verify actual Engine V2 save/reopen and intermediate frames.
        int timingPart=-1;QVector<slideshow::PptxEntrance> timingPlans;
        int bestScore=-1;
        QMap<int,QVector<slideshow::PptxEntrance>> allTimingPlans;
        for(int part=0;part<entries.size();++part){
            QByteArray xml;const auto* item=zip.find(entries[part]);
            QVector<slideshow::PptxEntrance> plans;
            if(!item||!zip.read(*item,&xml,&error,32LL*1024*1024)||
               !slideshow::pptxAutomaticEntrances(xml,&plans)||plans.isEmpty())continue;
            allTimingPlans.insert(part,plans);
            int score=int(plans.size());
            for(const auto& plan:plans)if(plan.turnAndGrow&&plans.size()>1)score+=100;
            if(score>bestScore){bestScore=score;timingPart=part;timingPlans=plans;}
        }
        if(timingPart<0||timingPlans.size()<2){std::cerr<<"FAIL no multi-entrance slide for batch QA"<<std::endl;return 1;}
        QMap<int,QList<ppttransition::NativeTimingEdit>> timingEdits;
        QMap<int,QHash<unsigned,ppttransition::NativeTimingEdit>> timingBySlide;
        int otherPart=-1;
        for(auto it=allTimingPlans.cbegin();it!=allTimingPlans.cend();++it)
            if(it.key()!=timingPart&&qAbs(it.key()-timingPart)>1){otherPart=it.key();break;}
        if(otherPart<0){std::cerr<<"FAIL no noncontiguous slide for timing QA"<<std::endl;return 1;}
        for(int part:{timingPart,otherPart}){
            for(const auto& plan:allTimingPlans.value(part)){
                const int duration=plan.plan.durationMs>=9900?plan.plan.durationMs-100:plan.plan.durationMs+100;
                const int delay=plan.delayMs<=29900?plan.delayMs+100:plan.delayMs;
                const ppttransition::NativeTimingEdit edit{plan.shapeId,plan.delayMs,plan.plan.durationMs,delay,duration};
                timingEdits[part+1].append(edit);timingBySlide[part].insert(plan.shapeId,edit);
            }
        }
        const auto timingFingerprint=ppttransition::sourceFingerprint(editCopy);
        auto staleEdits=timingEdits;staleEdits[otherPart+1][0].expectedDuration=-1;
        const auto rejectedTiming=temp.filePath("rejected-native-timing.pptx");
        if(ppttransition::createNativeAutomaticTimingDeckCopy(editCopy,rejectedTiming,staleEdits,timingFingerprint).ok||
           QFileInfo::exists(rejectedTiming)||ppttransition::sourceFingerprint(editCopy)!=timingFingerprint){
            std::cerr<<"FAIL invalid multi-slide timing transaction was not atomic"<<std::endl;return 1;
        }
        const auto timingCopy=temp.filePath("native-edit-timing.pptx");
        const auto timingResult=ppttransition::createNativeAutomaticTimingDeckCopy(editCopy,timingCopy,timingEdits,timingFingerprint);
        if(!timingResult.ok){std::cerr<<"FAIL native timing package edit "<<timingResult.error.toStdString()<<std::endl;return 1;}
        auto edited=engine->open(pathOf(timingCopy),&err);
        if(!edited||edited->partCount()!=11||!edited->canSaveImportedPptx()||
           !edited->setPatchedPresentationOrigin(pathOf(args[3]),"Native edit QA")){
            std::cerr<<"FAIL reopen edited package "<<err<<std::endl;return 1;
        }
        edited->waitInputIdle(350,4000);
        const auto editedSave=temp.filePath("native-edited-saved.pptx");
        const auto editedResult=edited->saveAs(pathOf(editedSave),dung::SaveOptions{});
        if(!editedResult.ok||edited->modified()||
           ppttransition::sourceFingerprint(editedSave)!=ppttransition::sourceFingerprint(timingCopy)){
            std::cerr<<"FAIL edited package save fidelity "<<editedResult.message<<std::endl;return 1;
        }
        {
            ft::ZipReader editedZip;
            if(!editedZip.open(editedSave,&error)||ppttransition::slideEntries(editedSave,&error)!=entries)return 1;
            for(int part=0;part<entries.size();++part){
                QByteArray before,after;
                const auto* old=zip.find(entries[part]);const auto* now=editedZip.find(entries[part]);
                if(!old||!now||!zip.read(*old,&before,&error,32LL*1024*1024)||
                   !editedZip.read(*now,&after,&error,32LL*1024*1024))return 1;
                QVector<slideshow::PptxEntrance> plans;slideshow::pptxAutomaticEntrances(after,&plans);
                if(slideshow::nativeSlideTiming(after).morphMs!=expectedMorph[part]||
                   int(plans.size())!=expectedEffects[part]||(part!=editPart&&!timingBySlide.contains(part)&&before!=after)){
                    std::cerr<<"FAIL native edit changed unrelated slide or timing "<<part+1<<std::endl;return 1;
                }
                QVector<slideshow::PptxEntrance> oldPlans;slideshow::pptxAutomaticEntrances(before,&oldPlans);
                if(oldPlans.size()!=plans.size())return 1;
                for(int i=0;i<plans.size();++i){
                    const auto& oldPlan=oldPlans[i];const auto& actual=plans[i];
                    const auto timingByShape=timingBySlide.value(part);
                    const bool selected=timingByShape.contains(oldPlan.shapeId);
                    const auto expected=timingByShape.value(oldPlan.shapeId);
                    if(actual.shapeId!=oldPlan.shapeId||actual.plan.kind!=oldPlan.plan.kind||
                       actual.plan.dx!=oldPlan.plan.dx||actual.plan.dy!=oldPlan.plan.dy||
                       actual.turnAndGrow!=oldPlan.turnAndGrow||
                       actual.delayMs!=(selected?expected.delay:oldPlan.delayMs)||
                       actual.plan.durationMs!=(selected?expected.duration:oldPlan.plan.durationMs)){
                        std::cerr<<"FAIL saved automatic timing verification "<<part+1<<std::endl;return 1;
                    }
                }
                if(part==editPart){
                    QList<ppttransition::NativeTextRun> actualRuns;QList<ppttransition::NativeGeometry> actualObjects;
                    if(!ppttransition::nativeTextRuns(after,&actualRuns).ok||actualRuns.size()!=runs.size()||actualRuns.first().text!=revised||
                       (textEdits.size()>1&&actualRuns.last().text!=textEdits.last().replacement)||
                       !ppttransition::nativeGeometry(after,&actualObjects).ok||actualObjects.isEmpty()||
                       actualObjects.first().shapeId!=moved.shapeId||actualObjects.first().x!=moved.x){
                        std::cerr<<"FAIL saved edited content verification"<<std::endl;return 1;
                    }
                }
            }
        }
        edited.reset();
        if(!doc->activateView()||ppttransition::sourceFingerprint(args[3])!=originalFingerprint)return 1;
        std::cout<<"PASS Engine V2 reopen and save native text/geometry/batch timing edits; all Morph and entrance effects retained"<<std::endl;
        // Verify pixels and actual timers on BOTH the source and the edited,
        // saved package. The source's checksum is rechecked for each run.
        auto runDeck=[&](dung::Document* deck,const QString& reportDir,const char* label)->int{
            if(!deck||!deck->activateView()||!deck->supportsSlideLayers()||deck->partCount()!=11||
               !QDir().mkpath(reportDir))return 1;
            long pw=0,ph=0;deck->documentSize(pw,ph);
            if(pw<=0||ph<=0)return 1;
            deck->setClientView(512,512,int(pw),int(ph),0,0,int(pw),int(ph));
            deck->waitInputIdle(350,4000);
            std::cout<<"BEGIN "<<label<<" 11-slide playback"<<std::endl;
            const int editorPart=deck->currentPart();
            auto* show=new SlideShow(deck,0,nullptr,false);
            QPointer<SlideShow> live(show);
            // A large deck must not inflate every slide's XML before the
            // first frame. The original and edited snapshots use the same path.
            if(show->property("nativeTimingSlidesRead").toInt()!=1){
                std::cerr<<"FAIL initial playback parsed more or fewer than one slide timing"<<std::endl;
                delete show;return 1;
            }
            auto pump=[&](int ms){
                QElapsedTimer clock;clock.start();
                while(live&&clock.elapsed()<ms){QApplication::processEvents();QThread::msleep(10);}
                return bool(live);
            };
            auto save=[&](int slide,const QString& phase){
                if(!live)return false;
                return live->grab().toImage().save(QDir(reportDir).filePath(QString("slide-%1-%2.png").arg(slide,2,10,QLatin1Char('0')).arg(phase)));
            };
            // Do not click through slide 1: it must advance using explicit advTm=0.
            int morphPassed=0,effectPassed=0,slidesPassed=0;
            for(int slide=2;slide<=11;++slide){
                QElapsedTimer deadline;deadline.start();
                while(live&&live->property("presentedSlide").toInt()!=slide&&deadline.elapsed()<20000)pump(10);
                if(!live||live->property("presentedSlide").toInt()!=slide){
                    std::cerr<<"FAIL did not reach slide "<<slide<<std::endl;if(live)delete live.data();return 1;
                }
                if(live->property("nativeTimingSlidesRead").toInt()!=slide){
                    std::cerr<<"FAIL lazy timing count at slide "<<slide<<std::endl;
                    delete live.data();return 1;
                }
                if(expectedMorph[slide-1]>0){
                    if(!live->property("nativeMorphActive").toBool()||!save(slide,"morph-start")){
                        std::cerr<<"FAIL Morph fallback on slide "<<slide<<std::endl;if(live)delete live.data();return 1;
                    }
                    const int moving=live->property("nativeMorphMovingPairs").toInt();
                    // The exact reference has visibly matched geometric
                    // changes entering slides 2–10, independently confirmed
                    // from its original creation IDs and transform records.
                    if(exactReference&&slide<=10&&moving<1){
                        std::cerr<<"FAIL no geometric Morph pair on slide "<<slide<<std::endl;delete live.data();return 1;
                    }
                    const auto before=live->grab().toImage();
                    pump(expectedMorph[slide-1]/2);
                    const auto middle=live->grab().toImage();
                    if(!save(slide,"morph-mid")||before==middle){
                        std::cerr<<"FAIL unchanged Morph frame on slide "<<slide<<std::endl;if(live)delete live.data();return 1;
                    }
                    deadline.restart();
                    while(live&&!live->property("nativeMorphCompleted").toBool()&&deadline.elapsed()<10000)pump(10);
                    const int rendered=live?live->property("nativeMorphPaintedFrames").toInt():0;
                    if(!live||!live->property("nativeMorphCompleted").toBool()||rendered<5){
                        std::cerr<<"FAIL Morph intermediate rendering on slide "<<slide<<" frames="<<rendered;
                        if(live)std::cerr<<" "<<live->property("nativeMorphFailure").toString().toStdString();
                        std::cerr<<std::endl;if(live)delete live.data();return 1;
                    }
                    std::cout<<"PASS Morph intermediate frames slide "<<slide<<": "<<rendered<<" moving pairs="<<moving<<std::endl;
                    ++morphPassed;
                }
                if(expectedEffects[slide-1]){
                    if(live->property("nativePptxEntranceCount").toInt()!=expectedEffects[slide-1]){
                        std::cerr<<"FAIL original entrances on slide "<<slide<<std::endl;if(live)delete live.data();return 1;
                    }
                    save(slide,"entrance-start");
                    pump(250);save(slide,"entrance-mid");
                    deadline.restart();
                    while(live&&!live->property("nativePptxEntranceCompleted").toBool()&&deadline.elapsed()<10000)pump(10);
                    if(!live||!live->property("nativePptxEntranceCompleted").toBool()){
                        std::cerr<<"FAIL entrance timer on slide "<<slide<<std::endl;if(live)delete live.data();return 1;
                    }
                    effectPassed+=expectedEffects[slide-1];
                }
                if(!save(slide,"final")||deck->currentPart()!=editorPart||deck->modified()){
                    std::cerr<<"FAIL final frame or editor state on slide "<<slide<<std::endl;if(live)delete live.data();return 1;
                }
                ++slidesPassed;
                if(slide<11)key(show,Qt::Key_Right);
            }
            // Revisit slide 10 then play its incoming successor again.
            // Both have no entrance effects in the reference timing profile.
            // The immutable scene cache must be used without changing the
            // source, editor part, or the native Morph endpoint checks.
            if(live&&slidesPassed==10){
                const int hitsBefore=live->property("nativeMorphReplayHits").toInt();
                key(show,Qt::Key_1);key(show,Qt::Key_0);key(show,Qt::Key_Return);
                if(!live||live->property("presentedSlide").toInt()!=10){
                    std::cerr<<"FAIL revisit slide 10"<<std::endl;if(live)delete live.data();return 1;
                }
                QElapsedTimer replay;replay.start();
                key(show,Qt::Key_Right);
                const auto prepareMs=replay.elapsed();
                if(!live||live->property("presentedSlide").toInt()!=11||
                   live->property("nativeTimingSlidesRead").toInt()!=11||
                   !live->property("nativeMorphActive").toBool()){
                    std::cerr<<"FAIL replay Morph on slide 11"<<std::endl;if(live)delete live.data();return 1;
                }
                const int hits=live->property("nativeMorphReplayHits").toInt()-hitsBefore;
                QElapsedTimer deadline;deadline.start();
                while(live&&!live->property("nativeMorphCompleted").toBool()&&deadline.elapsed()<10000)pump(10);
                if(!live||!live->property("nativeMorphCompleted").toBool()||
                   live->property("nativeMorphPaintedFrames").toInt()<5||
                   deck->currentPart()!=editorPart||deck->modified()||
                   (qEnvironmentVariableIsSet("DUNG_PPT_REQUIRE_REPLAY_CACHE")&&hits<1)){
                    std::cerr<<"FAIL replay verification, cache hits="<<hits<<std::endl;if(live)delete live.data();return 1;
                }
                std::cout<<"PASS Morph revisit 10 -> 11, replay cache hits="<<hits
                         <<" preparation ms="<<prepareMs<<std::endl;
            }
            if(live)delete live.data();
            const bool ok=slidesPassed==10&&morphPassed==10&&effectPassed==18&&
                ppttransition::sourceFingerprint(args[3])==originalFingerprint;
            std::cout<<(ok?"PASS":"FAIL")<<" "<<label<<" 11-slide playback, Morph="<<morphPassed
                     <<" entrances="<<effectPassed<<" source unchanged"<<std::endl;
            return ok?0:1;
        };
        if(runDeck(doc.get(),args[4],"original"))return 1;
        // Reload the saved file, rather than only testing the in-memory
        // document that generated it. This catches reopen/import regressions.
        auto reopened=engine->open(pathOf(editedSave),&err);
        if(!reopened||!reopened->canSaveImportedPptx()){
            std::cerr<<"FAIL reopen saved edited presentation "<<err<<std::endl;return 1;
        }
        const auto editedFingerprint=ppttransition::sourceFingerprint(editedSave);
        if(editedFingerprint.size()!=32||runDeck(reopened.get(),QDir(args[4]).filePath("edited"),"edited-saved")||
           ppttransition::sourceFingerprint(editedSave)!=editedFingerprint){
            std::cerr<<"FAIL saved edited presentation playback or source mutation"<<std::endl;return 1;
        }
        std::cout<<"PASS both original and saved edited presentations play all Morph and entrances"<<std::endl;
        // Invalidate only the disposable reopened document. A previously
        // verified native-copy save must not turn into a lossy engine export.
        const auto guarded=temp.filePath("stale-snapshot-save.pptx");
        dung::SaveOptions exact;exact.requireVerbatimPptx=true;
        reopened->markModified();
        const auto refused=reopened->saveAs(pathOf(guarded),exact);
        if(refused.ok||QFileInfo::exists(guarded)){
            std::cerr<<"FAIL stale native snapshot save must not export"<<std::endl;return 1;
        }
        reopened->addImportFeatureRisk({"pptx-morph","Morph","Native package recovery test",totalMorph,false,true});
        bool registered=false;
        for(const auto& risk:reopened->featureLoss())if(risk.id=="pptx-morph"&&risk.count>0)registered=true;
        if(!registered){std::cerr<<"FAIL Morph recovery risk was not registered"<<std::endl;return 1;}
        const auto retained=temp.filePath("retained-recovery.pptx");
        if(!QFile::copy(editedSave,retained)||ppttransition::sourceFingerprint(retained)!=editedFingerprint){
            std::cerr<<"FAIL prepare last valid recovery fixture"<<std::endl;return 1;
        }
        err.clear();
        if(reopened->saveRecoveryCopy(pathOf(retained),&err)){
            std::cerr<<"FAIL stale Morph recovery unexpectedly exported"<<std::endl;return 1;
        }
        if(ppttransition::sourceFingerprint(retained)!=editedFingerprint){
            std::cerr<<"FAIL rejected recovery changed previous package: "<<err<<std::endl;return 1;
        }
        std::cout<<"PASS stale native snapshot save blocked; last valid Morph recovery retained"<<std::endl;
        return 0;
    }
    if(args.size()!=3){std::cerr<<"usage: dung-pptplaybacktest PROGRAM PPTX or --original PROGRAM PPTX REPORT_DIR\n";return 2;}
    // Exercise the same painter used by the real SlideShow. Endpoints,
    // intermediate frames and direction must differ from a static cut.
    {
        using namespace slideshow;
        QImage oldFrame(128,128,QImage::Format_ARGB32_Premultiplied),newFrame=oldFrame;
        oldFrame.fill(Qt::red);newFrame.fill(Qt::blue);
        auto draw=[&](const TransitionPlan& plan,qreal t){
            QImage img(128,128,QImage::Format_ARGB32_Premultiplied);img.fill(Qt::black);
            QPainter p(&img);paintTransition(p,QRectF(0,0,128,128),oldFrame,newFrame,plan,t);p.end();return img;
        };
        const auto fade=transitionPlan(QJsonObject{{"transitionType","Fade"},{"transitionSubtype","CrossFade"},{"transitionDuration",500}});
        const auto push=transitionPlan(QJsonObject{{"transitionType","PushWipe"},{"transitionSubtype","FromRight"},{"transitionDuration",500}});
        const auto wipe=transitionPlan(QJsonObject{{"transitionType","BarWipe"},{"transitionSubtype","LeftToRight"},{"transitionDirection",true},{"transitionDuration",500}});
        const auto dissolve=transitionPlan(QJsonObject{{"transitionType","Dissolve"},{"transitionDuration",500}});
        for(const auto& plan:{fade,push,wipe,dissolve}){
            if(plan.kind==TransitionKind::Cut||draw(plan,0)!=oldFrame||draw(plan,1)!=newFrame||
               draw(plan,.5)==oldFrame||draw(plan,.5)==newFrame){
                std::cerr<<"FAIL transition endpoints/intermediate pixels"<<std::endl;return 1;
            }
        }
        const auto pushMid=draw(push,.5),wipeMid=draw(wipe,.5);
        if(pushMid.pixelColor(8,64)!=Qt::red||pushMid.pixelColor(120,64)!=Qt::blue||
           wipeMid.pixelColor(8,64)!=Qt::blue||wipeMid.pixelColor(120,64)!=Qt::red||
           draw(dissolve,.5)!=draw(dissolve,.5)||
           transitionPlan(QJsonObject{{"transitionType","Zoom"},{"transitionDuration",500}}).kind!=TransitionKind::Cut){
            std::cerr<<"FAIL direction or unsupported fallback"<<std::endl;return 1;
        }
        const auto silk=signaturePlan(SignatureStyle::SilkWave),prism=signaturePlan(SignatureStyle::PrismTiles),
                   focus=signaturePlan(SignatureStyle::FocusLens),ink=signaturePlan(SignatureStyle::InkBloom),
                   hologram=signaturePlan(SignatureStyle::HologramScan);
        for(const auto& plan:{silk,prism,focus,ink,hologram}){
            if(plan.kind==TransitionKind::Cut||plan.durationMs<=0||
               draw(plan,0)!=oldFrame||draw(plan,1)!=newFrame||
               draw(plan,.5)==oldFrame||draw(plan,.5)==newFrame||
               draw(plan,.35)==draw(plan,.65)){
                std::cerr<<"FAIL signature transition endpoints/motion"<<std::endl;return 1;
            }
        }
        if(draw(silk,.5)==draw(prism,.5)||draw(silk,.5)==draw(focus,.5)||
           draw(prism,.5)==draw(focus,.5)||signaturePlan(SignatureStyle::Native).kind!=TransitionKind::Cut){
            std::cerr<<"FAIL distinct signature effects"<<std::endl;return 1;
        }
        if(draw(ink,.4)==draw(hologram,.4)||draw(ink,.4)==draw(focus,.4)||
           draw(hologram,.4)==draw(silk,.4)){
            std::cerr<<"FAIL distinct ink and hologram effects"<<std::endl;return 1;
        }
        const QList<QPair<QString,QString>> extraMasks{
            {"BlindWipe","Vertical"},{"EllipseWipe","Horizontal"},{"IrisWipe","Diamond"},
            {"PineWheelWipe","4Blade"},{"CheckerBoardWipe","Across"},{"BarnDoorWipe","Vertical"}};
        for(const auto& mask:extraMasks){
            const auto plan=transitionPlan(QJsonObject{{"transitionType",mask.first},{"transitionSubtype",mask.second},
                {"transitionDirection",true},{"transitionDuration",500}});
            if(plan.kind==TransitionKind::Cut||draw(plan,0)!=oldFrame||draw(plan,1)!=newFrame||
               draw(plan,.4)==oldFrame||draw(plan,.4)==newFrame||draw(plan,.3)==draw(plan,.6)){
                std::cerr<<"FAIL extended transition mask "<<mask.first.toStdString()<<std::endl;return 1;
            }
        }
        std::cout<<"PASS extended masks and existing transition painter"<<std::endl;
    }
    {
        const auto tree=QJsonDocument::fromJson(R"({"nodeName":"Par","nodeType":"OnClick","children":[{"nodeName":"Set","attributeName":"Visibility","to":"visible","targetElement":"shape","begin":"0s"},{"nodeName":"TransitionFilter","targetElement":"shape","transitionType":"Fade","transitionSubType":"CrossFade","dur":"0.75s","begin":"0s"}]})").object();
        QVector<slideshow::ClickEntrance> plans;
        if(!slideshow::findEntrancePlans(tree,&plans)||plans.size()!=1||
           plans[0].plan.kind!=slideshow::TransitionKind::Fade||plans[0].plan.durationMs!=750){
            std::cerr<<"FAIL entrance filter metadata"<<std::endl;return 1;
        }
        auto invalid=tree;auto children=invalid.value("children").toArray();
        auto leaf=children[1].toObject();leaf.insert("targetElement","wrong");children[1]=leaf;invalid.insert("children",children);
        if(slideshow::findEntrancePlans(invalid,&plans)){
            std::cerr<<"FAIL mismatched animation target accepted"<<std::endl;return 1;
        }
        QImage first(64,64,QImage::Format_ARGB32_Premultiplied);first.fill(Qt::white);
        QImage second=first.copy();second.setPixelColor(3,4,Qt::blue);second.setPixelColor(18,22,Qt::red);
        if(slideshow::changedBounds(first,second)!=QRect(QPoint(3,4),QPoint(18,22))){
            std::cerr<<"FAIL object animation bounds"<<std::endl;return 1;
        }
    }
    {
        using namespace slideshow;
        const auto fly=QJsonDocument::fromJson(R"({"nodeName":"Par","nodeType":"OnClick","children":[{"nodeName":"Set","attributeName":"Visibility","to":"visible","targetElement":"shape"},{"nodeName":"Animate","attributeName":"X","targetElement":"shape","dur":"0.8s","values":"0-width/2;x","keyTimes":"0;1"}]})").object();
        const auto zoom=QJsonDocument::fromJson(R"({"nodeName":"Par","nodeType":"OnClick","children":[{"nodeName":"Set","attributeName":"Visibility","to":"visible","targetElement":"shape"},{"nodeName":"Animate","attributeName":"Width","targetElement":"shape","dur":"0.8s","values":"0;width"},{"nodeName":"Animate","attributeName":"Height","targetElement":"shape","dur":"0.8s","values":"0;height"}]})").object();
        QVector<ClickEntrance> plans;
        if(!findEntrancePlans(fly,&plans)||plans[0].plan.kind!=TransitionKind::Fly||plans[0].plan.dx!=-1||
           !findEntrancePlans(zoom,&plans)||plans[0].plan.kind!=TransitionKind::Zoom){
            std::cerr<<"FAIL motion metadata"<<std::endl;return 1;
        }
        QImage layer(100,100,QImage::Format_ARGB32_Premultiplied);layer.fill(Qt::transparent);
        {QPainter p(&layer);p.fillRect(QRect(60,40,20,20),Qt::blue);}
        auto frame=[&](TransitionPlan plan,qreal f){
            QImage result(100,100,QImage::Format_ARGB32_Premultiplied);result.fill(Qt::white);
            QPainter p(&result);paintMotionLayer(p,QRectF(0,0,100,100),layer,QRect(60,40,20,20),plan,f);
            p.fillRect(QRect(65,45,4,4),Qt::red);p.end();return result;
        };
        const auto f=frame({TransitionKind::Fly,800,-1,0},.5);
        const auto z=frame({TransitionKind::Zoom,800,0,0},.5);
        if(f.pixelColor(30,50)!=Qt::blue||f.pixelColor(70,50)!=Qt::white||
           z.pixelColor(70,50)!=Qt::blue||z.pixelColor(61,41)!=Qt::white||
           z.pixelColor(66,46)!=Qt::red||frame({TransitionKind::Fly,800,-1,0},1)!=frame({TransitionKind::Zoom,800,0,0},1)){
            std::cerr<<"FAIL isolated motion layer and overlay order"<<std::endl;return 1;
        }
        std::cout<<"PASS isolated Fly/Zoom renderer and metadata"<<std::endl;
    }
    QTemporaryDir temp;
    if(!temp.isValid())return 2;
    QString error;
    const auto shapes=ppttransition::slideShapes(args[2],1,&error);
    if(shapes.size()!=2){std::cerr<<"Expected two fixture shapes: "<<error.toStdString()<<std::endl;return 1;}
    ppttransition::AnimationOptions options;
    options.shapeId=shapes.first().id;options.fade=false;options.durationMs=100;
    const auto animated=temp.filePath("animated.pptx");
    const auto made=ppttransition::createAnimationCopy(args[2],animated,1,options);
    if(!made.ok){std::cerr<<"Cannot create animated fixture: "<<made.error.toStdString()<<std::endl;return 1;}
    const auto uiFixture=qEnvironmentVariable("DUNG_PPT_UI_FIXTURE");
    if(!uiFixture.isEmpty()&&!QFile::copy(animated,uiFixture)){
        std::cerr<<"Cannot export animated UI fixture"<<std::endl;return 1;
    }
    std::string err;
    auto engine=dung::Engine::create(pathOf(args[1]),pathOf(temp.filePath("profile")),pathOf(temp.filePath("work")),&err);
    if(!engine){std::cerr<<err<<std::endl;return 1;}
    // Regression for a brand-new, never-saved presentation: reproduce the
    // actual editor snapshot route rather than using a pre-authored PPTX.
    {
        auto fresh=engine->createNew(dung::DocKind::Presentation,&err);
        if(!fresh){std::cerr<<"FAIL create fresh PPT "<<err<<std::endl;return 1;}
        long w=0,h=0;fresh->documentSize(w,h);
        if(w<=0||h<=0){std::cerr<<"FAIL fresh PPT page size"<<std::endl;return 1;}
        fresh->setClientView(512,512,int(w),int(h),0,0,int(w),int(h));
        QImage frame(512,512,QImage::Format_ARGB32_Premultiplied);
        if(!fresh->paintPartTile(frame.bits(),0,512,512,0,0,int(w),int(h))){std::cerr<<"FAIL render fresh PPT"<<std::endl;return 1;}
        const auto before=temp.filePath("fresh-before-shape.pptx");
        if(!fresh->saveRecoveryCopy(pathOf(before),&err)){std::cerr<<"FAIL baseline fresh PPT "<<err<<std::endl;return 1;}
        QString why;const auto baseline=ppttransition::slideShapes(before,1,&why);
        std::cout<<"Fresh baseline shape count "<<baseline.size()<<" : "<<why.toStdString()<<std::endl;
        if(!fresh->activateView()){std::cerr<<"FAIL activate fresh PPT"<<std::endl;return 1;}
        fresh->command(".uno:BasicShapes.rectangle");
        fresh->waitInputIdle(350,4000);
        // Windows may insert immediately; Linux may arm a drawing tool.
        // Snapshot after the command before issuing any additional gesture.
        auto source=temp.filePath("fresh-command-snapshot.pptx");
        if(!fresh->saveRecoveryCopy(pathOf(source),&err)){std::cerr<<"FAIL export fresh PPT "<<err<<std::endl;return 1;}
        auto targets=ppttransition::slideShapes(source,1,&why);
        if(!why.isEmpty()){std::cerr<<"FAIL inspect fresh command snapshot "<<why.toStdString()<<std::endl;return 1;}
        if(targets.size()==baseline.size()){
            if(!fresh->activateView()){std::cerr<<"FAIL activate fresh drawing view"<<std::endl;return 1;}
            const int x1=int(w*.72),y1=int(h*.78),x2=int(w*.90),y2=int(h*.93);
            fresh->postMouse(0,x1,y1,1,1,0);fresh->postMouse(2,x2,y2,1,1,0);fresh->postMouse(1,x2,y2,1,1,0);
            fresh->waitInputIdle(350,4000);
            source=temp.filePath("fresh-unsaved-snapshot.pptx");
            if(!fresh->saveRecoveryCopy(pathOf(source),&err)){std::cerr<<"FAIL export fresh PPT after draw "<<err<<std::endl;return 1;}
            targets=ppttransition::slideShapes(source,1,&why);
        }
        for(const auto& target:targets)std::cout<<"Fresh PPT target "<<target.id<<" "<<target.name.toStdString()<<std::endl;
        if(targets.size()!=baseline.size()+1){std::cerr<<"FAIL fresh PPT expected one newly inserted object: "<<why.toStdString()<<std::endl;return 1;}
        ppttransition::AnimationOptions effect;effect.shapeId=targets.last().id;effect.fade=true;effect.durationMs=750;
        const auto dest=temp.filePath("fresh-animated.pptx");const auto hash=ppttransition::sourceFingerprint(source);
        const auto result=ppttransition::createAnimationCopy(source,dest,1,effect,hash);
        if(!result.ok){std::cerr<<"FAIL fresh PPT Animation export: "<<result.error.toStdString()<<std::endl;return 1;}
        if(ppttransition::sourceFingerprint(source)!=hash){std::cerr<<"FAIL fresh PPT source modified"<<std::endl;return 1;}
        auto reopened=engine->open(pathOf(dest),&err);
        if(!reopened){std::cerr<<"FAIL fresh PPT animated document open "<<err<<std::endl;return 1;}
        reopened->setClientView(512,512,int(w),int(h),0,0,int(w),int(h));
        reopened->waitInputIdle(350,4000);
        const auto info=QByteArray::fromStdString(reopened->presentationInfo());
        std::cout<<"Fresh PPT metadata: "<<info.constData()<<std::endl;
        const bool requireNative=qEnvironmentVariableIsSet("DUNG_REQUIRE_NATIVE_ENTRANCE")||reopened->supportsSlideLayers();
        if((requireNative||!info.isEmpty())&&!ppteffect::hasAnimation(info,0)){std::cerr<<"FAIL fresh PPT no Animation target in engine metadata"<<std::endl;return 1;}
        if(!verifyFreshFade(dest,int(targets.size()),effect.shapeId)){std::cerr<<"FAIL fresh PPT source effect XML"<<std::endl;return 1;}
        const auto roundtrip=temp.filePath("fresh-animation-roundtrip.pptx");
        if(!reopened->saveRecoveryCopy(pathOf(roundtrip),&err,true)){std::cerr<<"FAIL fresh PPT Animation roundtrip save "<<err<<std::endl;return 1;}
        auto verified=engine->open(pathOf(roundtrip),&err);
        if(!verified){std::cerr<<"FAIL fresh PPT Animation roundtrip open "<<err<<std::endl;return 1;}
        verified->waitInputIdle(350,4000);
        const auto roundtripInfo=QByteArray::fromStdString(verified->presentationInfo());
        if((requireNative||!info.isEmpty()||!roundtripInfo.isEmpty())&&
           (!ppteffect::hasAnimation(roundtripInfo,0)||!ppteffect::equivalent(info,roundtripInfo,reopened->partCount()))){
            std::cerr<<"FAIL fresh PPT Animation roundtrip metadata: "<<roundtripInfo.constData()<<std::endl;return 1;
        }
        if(!verifyFreshFade(roundtrip,int(targets.size()))){std::cerr<<"FAIL fresh PPT engine-exported Fade XML"<<std::endl;return 1;}
        std::cout<<"PASS create new unsaved presentation, add Animation and engine save/reopen with "
                 <<(info.isEmpty()?"XML verification (no native metadata ABI)":"native metadata and XML")<<std::endl;
    }
    // The diagram must be a real editable PPTX rendered by the engine,
    // not just well-formed XML or an image preview.
    {
        const auto source=QFileInfo(args[2]).absolutePath()+"/ppt-diagram-input.pptx";
        const auto fingerprint=ppttransition::sourceFingerprint(source);
        if(fingerprint.isEmpty()){std::cerr<<"FAIL diagram fixture missing"<<std::endl;return 1;}
        auto original=engine->open(pathOf(source),&err);
        if(!original||original->partCount()!=2){std::cerr<<"FAIL open diagram fixture"<<std::endl;return 1;}
        auto render=[](dung::Document* doc,int part){
            if(!doc->activateView())return QImage{};
            long w=0,h=0;doc->documentSize(w,h);
            if(w<=0||h<=0)return QImage{};
            doc->setClientView(640,480,int(w),int(h),0,0,int(w),int(h));
            doc->waitInputIdle(350,4000);
            QImage frame(640,480,QImage::Format_ARGB32_Premultiplied);frame.fill(Qt::white);
            if(!doc->paintPartTile(frame.bits(),part,640,480,0,0,int(w),int(h)))return QImage{};
            return frame;
        };
        const auto blank=render(original.get(),0),neighbour=render(original.get(),1);
        if(blank.isNull()||neighbour.isNull()||blank==neighbour){std::cerr<<"FAIL diagram baseline"<<std::endl;return 1;}
        for(const auto layout:{pptdiagram::Layout::Process,pptdiagram::Layout::MindMap}){
            pptdiagram::Options o;o.title=QStringLiteral("Sơ đồ thử nghiệm");
            o.items={QStringLiteral("Ý tưởng"),QStringLiteral("Chuẩn bị"),QStringLiteral("Thực hiện"),QStringLiteral("Kết quả")};o.layout=layout;
            const auto path=temp.filePath(QStringLiteral("diagram-%1.pptx").arg(int(layout)));
            const auto made=ppttransition::createDiagramCopy(source,path,1,o,fingerprint);
            if(!made.ok){std::cerr<<"FAIL diagram export "<<made.error.toStdString()<<std::endl;return 1;}
            QString error;QList<pptdiagram::Node> planned;pptdiagram::plan(o,&planned);
            const auto shapes=ppttransition::slideShapes(path,1,&error);
            // Native shape inventory includes the attached connectors where supported.
            if(shapes.size()<planned.size()){
                std::cerr<<"FAIL diagram editable shape inventory "<<error.toStdString()<<std::endl;return 1;
            }
            auto generated=engine->open(pathOf(path),&err);
            if(!generated||generated->partCount()!=2){std::cerr<<"FAIL open exported diagram "<<err<<std::endl;return 1;}
            const auto changed=render(generated.get(),0),other=render(generated.get(),1);
            if(changed.isNull()||changed==blank||bluePixels(changed)<500||other!=neighbour||
               ppttransition::sourceFingerprint(source)!=fingerprint){
                std::cerr<<"FAIL diagram rendered pixels or unchanged neighbour: layout="<<int(layout)
                         <<" null="<<changed.isNull()<<" same="<<(changed==blank)<<" blue="<<bluePixels(changed)
                         <<" neighbourEqual="<<(other==neighbour)<<" sourceEqual="<<(ppttransition::sourceFingerprint(source)==fingerprint)<<std::endl;return 1;
            }
            std::cout<<"PASS native diagram render and editable shapes "<<int(layout)<<std::endl;
        }
    }
    auto doc=engine->open(pathOf(animated),&err);
    if(!doc){std::cerr<<err<<std::endl;return 1;}
    doc->setClientView(512,512,7680,7680,0,0,7680,7680);
    doc->waitInputIdle(350,4000);
    std::cout<<"Native animation metadata: "<<doc->presentationInfo()<<std::endl;
    // The working-copy path must not depend on volatile engine pointer IDs.
    const auto metadata=QByteArray::fromStdString(doc->presentationInfo());
    if(!metadata.isEmpty()){
        const auto inventory=pptpane::inspect(ppteffect::slide(metadata,0));
        if(!inventory.available||inventory.effects.size()!=1||inventory.effects.front().preset!="ooo-entrance-appear"){
            std::cerr<<"FAIL animation pane native effect inventory"<<std::endl;return 1;
        }
        std::cout<<"PASS animation pane native effect inventory"<<std::endl;
    }
    {
        // Based on actual Windows V2 PresentationInfo for Fade and Appear.
        const auto slide=QJsonDocument::fromJson(R"({"animations":{"root":{"nodeType":"TimingRoot","children":[{"nodeName":"Par","nodeType":"OnClick","presetId":"ooo-entrance-fade-in","children":[{"nodeName":"Set","dur":"0.001s","targetElement":"shape-a"},{"nodeName":"TransitionFilter","dur":"1s","targetElement":"shape-a"}]},{"nodeName":"Par","nodeType":"OnClick","presetId":"ooo-entrance-appear","children":[{"nodeName":"Set","dur":"0.001s","targetElement":"shape-b"}]},{"nodeName":"Par","nodeType":"AfterPrevious","presetId":"ooo-exit-disappear","children":[{"nodeName":"Set","dur":"0.001s","targetElement":"shape-a"}]}]}}})").object();
        const auto inventory=pptpane::inspect(slide);
        if(!inventory.available||inventory.effects.size()!=3||
           inventory.effects[0].durationMs!=1000||inventory.effects[1].durationMs!=1||
           inventory.effects[0].targetNumber!=1||inventory.effects[1].targetNumber!=2||
           inventory.effects[2].targetNumber!=1||inventory.effects[2].trigger!="AfterPrevious"||
           pptpane::secondsMs("indefinite")!=-1||pptpane::secondsMs("1.2s")!=1200){
            std::cerr<<"FAIL animation pane duration and target inventory"<<std::endl;return 1;
        }
        std::cout<<"PASS animation pane duration and target inventory"<<std::endl;
        const auto timelineSlide=QJsonDocument::fromJson(R"({"animations":{"root":{"nodeName":"Par","nodeType":"TimingRoot","children":[{"nodeName":"Seq","nodeType":"MainSequence","children":[{"nodeName":"Par","begin":"OnNext","children":[{"nodeName":"Par","begin":"0.4s","children":[{"nodeName":"Par","nodeType":"OnClick","begin":"0s","presetId":"ooo-entrance-fade-in","children":[{"nodeName":"Set","begin":"0s","dur":"0.001s","targetElement":"a"},{"nodeName":"TransitionFilter","begin":"0s","dur":"0.75s","targetElement":"a"}]}]}]},{"nodeName":"Par","begin":"OnNext","children":[{"nodeName":"Par","begin":"0s","presetId":"ooo-exit-disappear","children":[{"nodeName":"Set","begin":"indefinite","dur":"0.001s","targetElement":"a"}]}]}]}]}}})").object();
        const auto timeline=pptpane::inspect(timelineSlide);
        if(timeline.effects.size()!=2||timeline.effects[0].clickGroup!=1||timeline.effects[0].startMs!=400||timeline.effects[0].endMs!=1150||
           timeline.effects[1].clickGroup!=2||timeline.effects[1].startMs!=-1||timeline.effects[1].endMs!=-1){
            std::cerr<<"FAIL persistent animation timeline timing/unknown offset"<<std::endl;return 1;
        }
        std::cout<<"PASS persistent animation timeline timing and unknown offset safety"<<std::endl;
    }
    {
        const QByteArray a=R"({"slides":[{"index":0,"animations":{"root":{"id":"1","children":[{"targetElement":"a"},{"targetElement":"a"}]}}}]})";
        const QByteArray b=R"({"slides":[{"index":0,"animations":{"root":{"id":"2","children":[{"targetElement":"b"},{"targetElement":"b"}]}}}]})";
        const QByteArray bad=R"({"slides":[{"index":0,"animations":{"root":{"id":"3","children":[{"targetElement":"b"},{"targetElement":"c"}]}}}]})";
        const QByteArray empty=R"({"slides":[{"index":0,"animations":{"root":{"nodeType":"TimingRoot","children":[]}}}]})";
        if(!ppteffect::equivalent(a,b,1)||ppteffect::equivalent(a,bad,1)||ppteffect::hasAnimation(empty,0)||!ppteffect::hasAnimation(a,0)){
            std::cerr<<"FAIL effect metadata identity verification"<<std::endl;return 1;
        }
    }
    if(!metadata.isEmpty()){
        const auto roundtrip=temp.filePath("animation-roundtrip.pptx");
        std::string saveError;
        if(!doc->saveRecoveryCopy(pathOf(roundtrip),&saveError,true)){
            std::cerr<<"FAIL effect snapshot "<<saveError<<std::endl;return 1;
        }
        auto reopened=engine->open(pathOf(roundtrip),&err);
        if(!reopened||!ppteffect::hasAnimation(metadata,0)||
           !ppteffect::equivalent(metadata,QByteArray::fromStdString(reopened->presentationInfo()),doc->partCount())){
            std::cerr<<"FAIL effect roundtrip metadata"<<std::endl;return 1;
        }
        reopened.reset();
        if(!doc->activateView()){std::cerr<<"FAIL restore original presentation view"<<std::endl;return 1;}
        long width=0,height=0;doc->documentSize(width,height);
        if(width<=0||height<=0){std::cerr<<"FAIL original presentation geometry after roundtrip"<<std::endl;return 1;}
        std::cout<<"PASS effect save/reopen metadata and restore active view"<<std::endl;
    }
    const bool supported=doc->supportsSlideLayers();
    std::cout<<"Native layer ABI: "<<supported<<std::endl;
    const bool requireNative=qEnvironmentVariableIsSet("DUNG_REQUIRE_NATIVE_ENTRANCE");
    if(requireNative&&!supported){std::cerr<<"FAIL required native layer ABI missing"<<std::endl;return 1;}
    qputenv("DUNG_PPT_LAYER_TRACE","1");
    const int originalPart=doc->currentPart();
    auto* show=new SlideShow(doc.get(),0,nullptr,false);
    QApplication::processEvents();
    const auto before=show->grab().toImage();
    if(!presenterAction(show,Qt::Key_F1)){std::cerr<<"FAIL help menu action"<<std::endl;return 1;}
    const auto help=show->grab().toImage();
    key(show,Qt::Key_Right); // help must consume navigation keys
    if(show->grab().toImage()!=help){std::cerr<<"FAIL help consumed navigation"<<std::endl;return 1;}
    key(show,Qt::Key_Escape);
    if(help==before||show->grab().toImage()!=before||doc->currentPart()!=originalPart){
        std::cerr<<"FAIL presenter help does not restore slide"<<std::endl;return 1;
    }
    std::cout<<"PASS presenter help overlay and unchanged slide"<<std::endl;
    std::cout<<"Before click: "<<before.width()<<"x"<<before.height()<<" blue="<<bluePixels(before)<<" red="<<redPixels(before)<<std::endl;
    QPointer<SlideShow> safe(show);
    // Laser is a transient overlay, never a document operation or an animation click.
    if(!presenterAction(show,Qt::Key_L)){std::cerr<<"FAIL laser menu action"<<std::endl;return 1;}
    const QPointF center=QRectF(show->rect()).center();
    const QPointF global=show->mapToGlobal(center.toPoint());
    QMouseEvent move(QEvent::MouseMove,center,global,Qt::NoButton,Qt::NoButton,Qt::NoModifier);
    QCoreApplication::sendEvent(show,&move);
    const auto withLaser=show->grab().toImage();
    QMouseEvent click(QEvent::MouseButtonPress,center,global,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QCoreApplication::sendEvent(show,&click);
    const bool stillShowing=safe&&safe->isVisible();
    if(!stillShowing){std::cerr<<"FAIL laser click closed show"<<std::endl;std::_Exit(1);}
    const auto afterLaserClick=show->grab().toImage();
    if(!presenterAction(show,Qt::Key_L))return 1;
    const bool laserOk=!before.isNull()&&withLaser.size()==before.size()&&withLaser!=before&&
        withLaser==afterLaserClick&&show->grab().toImage()==before&&doc->currentPart()==originalPart;
    std::cout<<(laserOk?"PASS":"FAIL")<<" laser overlay visible, click does not advance, toggle restores original pixels"<<std::endl;
    if(!laserOk)std::_Exit(1);
    if(!presenterAction(show,Qt::Key_I))return 1;
    const QPointF end=center+QPointF(45,15);
    QMouseEvent penPress(QEvent::MouseButtonPress,center,global,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QCoreApplication::sendEvent(show,&penPress);
    QMouseEvent penMove(QEvent::MouseMove,end,show->mapToGlobal(end.toPoint()),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
    QCoreApplication::sendEvent(show,&penMove);
    QMouseEvent penRelease(QEvent::MouseButtonRelease,end,show->mapToGlobal(end.toPoint()),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QCoreApplication::sendEvent(show,&penRelease);
    const bool drawn=safe&&safe->isVisible()&&show->grab().toImage()!=before;
    if(!presenterAction(show,Qt::Key_U))return 1;
    const bool undoInk=show->grab().toImage()==before;
    QCoreApplication::sendEvent(show,&penPress);QCoreApplication::sendEvent(show,&penRelease);
    if(!presenterAction(show,Qt::Key_E)||!presenterAction(show,Qt::Key_I))return 1;
    const bool inkOk=drawn&&undoInk&&show->grab().toImage()==before&&doc->currentPart()==originalPart;
    std::cout<<(inkOk?"PASS":"FAIL")<<" temporary ink drawing, undo, clear and unchanged slide"<<std::endl;
    if(!inkOk)std::_Exit(1);
    if(!presenterAction(show,Qt::Key_Right))return 1;
    // Older system engines without the layer ABI must still render an intact
    // static show and navigate normally, never claim animation support.
    if(!supported){
        const bool ok=!before.isNull()&&bluePixels(before)>500&&redPixels(before)>500&&
            (!safe||!safe->isVisible())&&doc->currentPart()==originalPart;
        std::cout<<(ok?"PASS":"FAIL")<<" static fallback on engine without native layer ABI"<<std::endl;
        std::_Exit(ok?0:1);
    }
    // A static fallback would close a one-slide show instead of showing an effect.
    if(!safe||!safe->isVisible()){std::cerr<<"FAIL click advanced instead of playing effect"<<std::endl;std::_Exit(1);}
    const auto after=show->grab().toImage();
    if(!presenterAction(show,Qt::Key_Left))return 1;
    const auto undone=show->grab().toImage();
    const int b=bluePixels(before),a=bluePixels(after),r0=redPixels(before),r1=redPixels(after);
    std::cout<<"Native pixels blue before/after "<<b<<"/"<<a<<", red "<<r0<<"/"<<r1<<std::endl;
    const bool ok=!before.isNull()&&before.size()==after.size()&&before!=after&&before==undone&&
        a>b+500&&r0>500&&r1>500&&std::abs(r0-r1)<100&&doc->currentPart()==originalPart;
    std::cout<<(ok?"PASS":"FAIL")<<" actual entrance click/back preserves neighbour and editor slide"<<std::endl;
    delete show;
    if(!ok)std::_Exit(1);
    const auto sequence=temp.filePath("sequence.pptx");
    auto second=options;second.shapeId=shapes[1].id;
    const auto seq=ppttransition::createAnimationSequenceCopy(args[2],sequence,1,{options,second});
    if(!seq.ok){std::cerr<<seq.error.toStdString()<<std::endl;std::_Exit(1);}
    auto multi=engine->open(pathOf(sequence),&err);
    if(!multi){std::cerr<<err<<std::endl;std::_Exit(1);}
    multi->setClientView(512,512,7680,7680,0,0,7680,7680);
    multi->waitInputIdle(350,4000);
    std::cout<<"Multi metadata: "<<multi->presentationInfo()<<std::endl;
    const int originalMulti=multi->currentPart();
    auto* playback=new SlideShow(multi.get(),0,nullptr,false);
    QPointer<SlideShow> live(playback);
    QApplication::processEvents();
    const auto zero=playback->grab().toImage();
    key(playback,Qt::Key_Right);
    if(!live||!live->isVisible())std::_Exit(1);
    const auto one=playback->grab().toImage();
    key(playback,Qt::Key_Right);
    if(!live||!live->isVisible())std::_Exit(1);
    const auto two=playback->grab().toImage();
    key(playback,Qt::Key_Left);
    const auto backOne=playback->grab().toImage();
    key(playback,Qt::Key_Left);
    const auto backZero=playback->grab().toImage();
    const bool multiOk=bluePixels(zero)<100&&redPixels(zero)<100&&
        bluePixels(one)>500&&redPixels(one)<100&&
        bluePixels(two)>500&&redPixels(two)>500&&one==backOne&&zero==backZero&&
        multi->currentPart()==originalMulti;
    std::cout<<(multiOk?"PASS":"FAIL")<<" two native click entrances and backward steps"<<std::endl;
    delete playback;
    if(!multiOk)std::_Exit(1);
    // Real PPTX with one timed entrance; verify an actual intermediate frame
    // and return to the hidden state. This is deliberately not a static XML test.
    auto fadeOptions=options;fadeOptions.fade=true;fadeOptions.durationMs=1000;
    const auto fadeFile=temp.filePath("fade-entrance.pptx");
    if(!ppttransition::createAnimationCopy(args[2],fadeFile,1,fadeOptions).ok)std::_Exit(1);
    auto fadeDoc=engine->open(pathOf(fadeFile),&err);
    if(!fadeDoc)std::_Exit(1);
    fadeDoc->setClientView(512,512,7680,7680,0,0,7680,7680);
    fadeDoc->waitInputIdle(350,4000);
    std::cout<<"Fade metadata: "<<fadeDoc->presentationInfo()<<std::endl;
    auto* fadeShow=new SlideShow(fadeDoc.get(),0,nullptr,false);
    QPointer<SlideShow> liveFade(fadeShow);
    QApplication::processEvents();
    const auto hidden=fadeShow->grab().toImage();
    key(fadeShow,Qt::Key_Right);
    if(!liveFade||!liveFade->isVisible())std::_Exit(1);
    auto pump=[](int ms){QElapsedTimer elapsed;elapsed.start();while(elapsed.elapsed()<ms){QApplication::processEvents();QThread::msleep(10);}};
    pump(300);const auto middle=fadeShow->grab().toImage();
    pump(900);const auto finished=fadeShow->grab().toImage();
    key(fadeShow,Qt::Key_Left);
    const bool fadeOk=hidden!=middle&&middle!=finished&&bluePixels(finished)>bluePixels(hidden)+500&&
                      fadeShow->grab().toImage()==hidden;
    std::cout<<(fadeOk?"PASS":"FAIL")<<" native timed fade entrance with intermediate pixels"<<std::endl;
    delete fadeShow;
    if(!fadeOk)std::_Exit(1);
    // A one-slide deck with an entrance must autoplay its remaining
    // animation, stay visible, and stop when every effect is complete.
    auto* timed=new SlideShow(fadeDoc.get(),0,nullptr,false,nullptr,1000);
    QPointer<SlideShow> liveTimed(timed);
    QApplication::processEvents();
    const auto timedHidden=timed->grab().toImage();
    pump(2300);
    if(!liveTimed||!liveTimed->isVisible()){
        std::cerr<<"FAIL last slide autoplay closed the show"<<std::endl;std::_Exit(1);
    }
    const auto timedFinished=timed->grab().toImage();
    pump(1200);
    const bool autoOk=liveTimed&&liveTimed->isVisible()&&
        bluePixels(timedFinished)>bluePixels(timedHidden)+500&&timed->grab().toImage()==timedFinished;
    std::cout<<(autoOk?"PASS":"FAIL")<<" autoplay completes final slide entrance and stops"<<std::endl;
    delete timed;if(!autoOk)std::_Exit(1);
    // Exercise a file actually authored by Dung Office, then reopen a
    // retimed copy and verify the automatic player (not only the XML).
    if(fadeDoc->supportsSlideLayers()){
        auto firstAuto=options;firstAuto.fade=true;firstAuto.durationMs=900;
        firstAuto.trigger=ppttransition::AnimationTrigger::SlideStart;
        auto secondAuto=second;secondAuto.fade=false;
        secondAuto.filter=ppttransition::AnimationFilter::TurnAndGrow;
        secondAuto.trigger=ppttransition::AnimationTrigger::WithPrevious;
        secondAuto.delayMs=200;secondAuto.durationMs=1100;
        const auto authored=temp.filePath("authored-auto.pptx");
        const auto revised=temp.filePath("authored-auto-revised.pptx");
        if(!ppttransition::createAnimationSequenceCopy(args[2],authored,1,{firstAuto,secondAuto}).ok)
            std::_Exit(1);
        QList<ppttransition::AnimationOptions> decoded;
        if(!ppttransition::readAnimationSequence(authored,1,&decoded).ok||decoded.size()!=2)
            std::_Exit(1);
        decoded[1].durationMs=1300;
        if(!ppttransition::createReplaceAnimationSequenceCopy(authored,revised,1,decoded).ok)
            std::_Exit(1);
        for(const auto& file:{authored,revised}){
            auto candidate=engine->open(pathOf(file),&err);
            if(!candidate||!candidate->activateView())std::_Exit(1);
            candidate->setClientView(512,512,7680,7680,0,0,7680,7680);
            candidate->waitInputIdle(350,4000);
            const int original=candidate->currentPart();
            const bool testOriginalLayers=file==revised;
            if(testOriginalLayers)qputenv("DUNG_PPT_TEST_ORIGINAL_LAYERS","1");
            auto* automaticShow=new SlideShow(candidate.get(),0,nullptr,false);
            qunsetenv("DUNG_PPT_TEST_ORIGINAL_LAYERS");
            QPointer<SlideShow> safeAuto(automaticShow);
            const auto initial=automaticShow->grab().toImage();
            if(automaticShow->property("nativePptxEntranceCount").toInt()!=2){
                std::cerr<<"FAIL authored automatic layers: "<<automaticShow->property("nativePptxEntranceFailure").toString().toStdString()<<std::endl;
                delete automaticShow;std::_Exit(1);
            }
            pump(450);const auto middleAuto=automaticShow->grab().toImage();
            key(automaticShow,Qt::Key_F3);
            const auto pausedFrame=automaticShow->grab().toImage();
            pump(250);
            const bool paused=pausedFrame==automaticShow->grab().toImage()&&
                !automaticShow->property("nativePptxEntranceCompleted").toBool();
            key(automaticShow,Qt::Key_B);pump(200);
            const auto black=automaticShow->grab().toImage();
            key(automaticShow,Qt::Key_W);pump(200);
            const auto white=automaticShow->grab().toImage();
            key(automaticShow,Qt::Key_W);
            key(automaticShow,Qt::Key_F1);pump(200);key(automaticShow,Qt::Key_F1);
            const bool restored=black.pixelColor(black.width()/2,black.height()/2)==QColor(Qt::black)&&
                white.pixelColor(white.width()/2,white.height()/2)==QColor(Qt::white)&&
                pausedFrame==automaticShow->grab().toImage()&&
                !automaticShow->property("nativePptxEntranceCompleted").toBool();
            key(automaticShow,Qt::Key_F3);
            pump(1500);const auto finalAuto=automaticShow->grab().toImage();
            const bool firstPass=safeAuto&&paused&&restored&&initial!=middleAuto&&middleAuto!=finalAuto&&
                (!testOriginalLayers||automaticShow->property("nativeEntranceRetainedBytes").toLongLong()>0)&&
                automaticShow->property("nativePptxEntranceCompleted").toBool()&&
                bluePixels(finalAuto)>bluePixels(initial)+500&&redPixels(finalAuto)>redPixels(initial)+500&&
                candidate->currentPart()==original&&!candidate->modified();
            key(automaticShow,Qt::Key_F4);pump(150);
            const bool replayStarted=!automaticShow->property("nativePptxEntranceCompleted").toBool()&&
                automaticShow->grab().toImage()!=finalAuto;
            pump(1700);
            const bool passed=firstPass&&replayStarted&&automaticShow->property("nativePptxEntranceCompleted").toBool()&&
                automaticShow->grab().toImage()==finalAuto;
            std::cout<<(passed?"PASS":"FAIL")<<" authored and reopened automatic Fade/Turn and Grow intermediate frames; "
                <<"original-layer="<<testOriginalLayers<<" paused="<<paused<<" restored="<<restored<<" replay="<<replayStarted<<std::endl;
            delete automaticShow;
            if(!passed)std::_Exit(1);
        }
    }
    // Author a new two-slide Morph deck using the same native duplication,
    // geometry and transition functions exposed in the desktop editor.
    const auto cloned=temp.filePath("author-clone.pptx");
    const auto moved=temp.filePath("author-move.pptx");
    const auto authoredMorph=temp.filePath("author-morph.pptx");
    const auto sourceHash=ppttransition::sourceFingerprint(args[2]);
    const auto clonedResult=ppttransition::createDuplicateSlideCopy(args[2],cloned,1,sourceHash);
    if(!clonedResult.ok){std::cerr<<"FAIL duplicate: "<<clonedResult.error.toStdString()<<std::endl;std::_Exit(1);}
    const auto parts=ppttransition::slideEntries(cloned,&error);
    ft::ZipReader cloneZip;QByteArray sourceSlide,duplicateSlide;
    if(parts.size()!=2||!cloneZip.open(cloned,&error))std::_Exit(1);
    const auto* firstEntry=cloneZip.find(parts[0]);const auto* secondEntry=cloneZip.find(parts[1]);
    if(!firstEntry||!secondEntry||!cloneZip.read(*firstEntry,&sourceSlide,&error)||
       !cloneZip.read(*secondEntry,&duplicateSlide,&error)||sourceSlide!=duplicateSlide||
       ppttransition::sourceFingerprint(args[2])!=sourceHash)std::_Exit(1);
    QList<ppttransition::NativeGeometry> geometry;
    if(!ppttransition::nativeGeometry(duplicateSlide,&geometry).ok||geometry.isEmpty())std::_Exit(1);
    auto changedGeometry=geometry.first();changedGeometry.y+=914400;
    if(!ppttransition::createNativeGeometryCopy(cloned,moved,2,geometry.first(),changedGeometry).ok)std::_Exit(1);
    ppttransition::Options morphOptions;morphOptions.effect=ppttransition::Effect::Morph;morphOptions.morphDurationMs=1500;
    if(!ppttransition::createMorphPairCopy(moved,authoredMorph,1,geometry.first(),changedGeometry,morphOptions).ok)std::_Exit(1);
    auto createdDeck=engine->open(pathOf(authoredMorph),&err);
    if(!createdDeck||createdDeck->partCount()!=2||!createdDeck->activateView())std::_Exit(1);
    createdDeck->setClientView(512,512,7680,7680,0,0,7680,7680);
    createdDeck->waitInputIdle(350,4000);
    auto* createdShow=new SlideShow(createdDeck.get(),0,nullptr,false);
    const auto authorInitial=createdShow->grab().toImage();
    const bool previewStarted=createdShow->previewIncomingTransition(1);
    const bool nativeStarted=createdShow->property("nativeMorphActive").toBool();
    pump(550);const auto authorMiddle=createdShow->grab().toImage();
    pump(1200);const auto authorFinal=createdShow->grab().toImage();
    const bool createdOk=previewStarted&&nativeStarted&&createdShow->property("nativeMorphMovingPairs").toInt()>0&&createdShow->property("nativeMorphCompleted").toBool()&&
        authorInitial!=authorMiddle&&authorMiddle!=authorFinal&&createdShow->property("nativeMorphPaintedFrames").toInt()>0;
    std::cout<<(createdOk?"PASS":"FAIL")<<" author duplicate slide, edit geometry, pair and play native Morph"<<std::endl;
    delete createdShow;if(!createdOk)std::_Exit(1);
    // Exercise real exported OOXML motion with native layer metadata, not just
    // the synthetic renderer. A static fallback on a one-slide fixture closes
    // on next, so it cannot be mistaken for successful animation playback.
    for(const auto filter:{ppttransition::AnimationFilter::FlyLeft,ppttransition::AnimationFilter::Zoom}){
        auto motionOptions=options;motionOptions.filter=filter;motionOptions.durationMs=1200;
        const bool zoom=filter==ppttransition::AnimationFilter::Zoom;
        const auto file=temp.filePath(zoom?"zoom-entrance.pptx":"fly-entrance.pptx");
        const auto made=ppttransition::createAnimationCopy(args[2],file,1,motionOptions);
        if(!made.ok){std::cerr<<"FAIL motion export "<<made.error.toStdString()<<std::endl;std::_Exit(1);}
        auto motionDoc=engine->open(pathOf(file),&err);
        if(!motionDoc){std::cerr<<"FAIL motion open "<<err<<std::endl;std::_Exit(1);}
        motionDoc->setClientView(512,512,7680,7680,0,0,7680,7680);
        motionDoc->waitInputIdle(350,4000);
        std::cout<<(zoom?"Zoom":"Fly")<<" metadata: "<<motionDoc->presentationInfo()<<std::endl;
        const auto originalPart=motionDoc->currentPart();
        auto* motionShow=new SlideShow(motionDoc.get(),0,nullptr,false);
        QPointer<SlideShow> liveMotion(motionShow);
        QApplication::processEvents();
        const auto initial=motionShow->grab().toImage();
        key(motionShow,Qt::Key_Right);
        if(!liveMotion||!liveMotion->isVisible()){
            std::cerr<<"FAIL native motion treated as static slide"<<std::endl;std::_Exit(1);
        }
        pump(350);const auto moving=motionShow->grab().toImage();
        pump(1000);const auto final=motionShow->grab().toImage();
        key(motionShow,Qt::Key_Left);
        const auto reversed=motionShow->grab().toImage();
        const bool motionOk=initial!=moving&&moving!=final&&bluePixels(final)>bluePixels(initial)+500&&
            initial==reversed&&redPixels(initial)>500&&
            std::abs(redPixels(initial)-redPixels(final))<100&&motionDoc->currentPart()==originalPart;
        std::cout<<(motionOk?"PASS":"FAIL")<<" actual "<<(zoom?"Zoom":"Fly")<<" entrance frames and reverse"<<std::endl;
        delete motionShow;
        if(!motionOk)std::_Exit(1);
    }
    std::_Exit(0);
}
