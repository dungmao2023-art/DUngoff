// SPDX-License-Identifier: MPL-2.0
#include "PptTransition.h"
#include "model/PresentationModel.h"
#include "model/SceneModel.h"
#include "model/TimingModel.h"
#include "model/AnimationSchedule.h"
#include "model/SceneMorph.h"
#include "model/NativeTransition.h"
#include "SlideNavigation.h"
#include "SimpleEntrance.h"
#include "MorphGeometry.h"
#include "MorphRenderer.h"
#include "PptxAutomaticPlayback.h"
#include "../../app/src/ppt/AnimationPaneModel.h"
#include "MorphScratch.h"
#include "../../app/src/word/PageMargins.h"
#include "../../app/src/tools/filetools/ZipLite.h"
#include <QJsonDocument>
#include <QLineF>
#include <QCoreApplication>
#include <QFile>
#include <QBuffer>
#include <QTemporaryDir>
#include <QSet>
#include <QXmlStreamReader>
#include <iostream>
using namespace ppttransition;
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    int errors = 0;
    auto check = [&](bool ok, const char* msg) { std::cout << (ok ? "PASS " : "FAIL ") << msg << '\n'; if (!ok) ++errors; };
    {
        using H=PlaybackHandoff;
        check(playbackHandoff(11,11,0,-1,true,false)==H::Ready,"Original eleven-slide OOXML playback uses package order");
        check(playbackHandoff(11,10,0,-1,true,false)==H::Ready,"Editor part mismatch cannot block original OOXML from beginning");
        check(playbackHandoff(11,0,0,-1,true,false)==H::Ready,"Original OOXML does not require a populated editor slide list");
        check(playbackHandoff(11,10,5,-1,true,false)==H::ConfirmFromStart,"Mismatched current slide requires explicit restart");
        check(playbackHandoff(11,11,5,6,false,true)==H::ConfirmFromStart,"Original-only playback cannot claim edited transition position");
        check(playbackHandoff(11,10,0,-1,false,false)==H::Refuse,"Edited re-export still requires matching part count");
        check(playbackHandoff(11,11,0,-1,false,true)==H::Ready,"Explicit original-only playback allows first slide");
        check(playbackHandoff(0,11,0,-1,true,false)==H::Refuse,"Empty package still refused");
        check(playbackHandoff(11,11,11,-1,true,false)==H::ConfirmFromStart,"Invalid initial slide requires restart consent");
    }
    {
        using namespace dung::pptmodel;
        ThemeContext theme;theme.mapping.insert("bg1","lt1");theme.palette.insert("lt1",QColor("#123ABC"));
        const QByteArray start="<p:sld xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\" xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\"><p:cSld>";
        const QByteArray end="</p:cSld></p:sld>";
        auto bg=[&](const QByteArray& fill){return start+"<p:bg><p:bgPr>"+fill+"<a:effectLst/></p:bgPr></p:bg>"+end;};
        const auto empty=start+end;
        const auto master=bg("<a:solidFill><a:schemeClr val=\"bg1\"/></a:solidFill>");
        const auto layout=bg("<a:solidFill><a:srgbClr val=\"E8D4C2\"/></a:solidFill>");
        const auto slide=bg("<a:solidFill><a:srgbClr val=\"AABBCC\"/></a:solidFill>");
        check(inheritedBackground(empty,empty,master,theme).color==QColor("#123ABC"),"Native PPTX inherits solid master theme background");
        check(inheritedBackground(empty,layout,master,theme).color==QColor("#E8D4C2"),"Layout background overrides master");
        check(inheritedBackground(slide,layout,master,theme).color==QColor("#AABBCC"),"Slide background overrides layout");
        const QByteArray themeXml=R"XML(<a:theme xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main"><a:themeElements><a:fmtScheme><a:bgFillStyleLst><a:solidFill><a:schemeClr val="phClr"/></a:solidFill><a:gradFill/><a:solidFill><a:srgbClr val="ABCDEF"/></a:solidFill><a:solidFill><a:schemeClr val="phClr"><a:tint val="50000"/></a:schemeClr></a:solidFill></a:bgFillStyleLst></a:fmtScheme></a:themeElements></a:theme>)XML";
        theme.solidBackgroundStyles=readSolidBackgroundStyles(themeXml);
        auto reference=[&](int index){return start+"<p:bg><p:bgRef idx=\""+QByteArray::number(index)+"\"><a:schemeClr val=\"bg1\"/></p:bgRef></p:bg>"+end;};
        check(theme.solidBackgroundStyles.size()==2&&solidBackground(reference(1001),theme).color==QColor("#123ABC"),"Master background reference uses theme placeholder color");
        check(solidBackground(reference(1003),theme).color==QColor("#ABCDEF"),"Theme style indexes preserve skipped gradient entries");
        check(!solidBackground(reference(1002),theme).color.isValid()&&!solidBackground(reference(1004),theme).warning.isEmpty(),"Unsupported gradient and transformed theme styles remain explicit warnings");
        const QByteArray imageBg=R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main" xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships"><p:cSld><p:bg><p:bgPr><a:blipFill><a:blip r:embed="rId7"/><a:stretch><a:fillRect/></a:stretch></a:blipFill><a:effectLst/></p:bgPr></p:bg></p:cSld></p:sld>)XML";
        check(simpleBackgroundImageId(imageBg)=="rId7","Native reader recognizes embedded stretched page background");
        auto effected=imageBg;
        effected.replace("<a:blip r:embed=\"rId7\"/>",
            "<a:blip r:embed=\"rId7\"><a:grayscl/><a:duotone><a:srgbClr val=\"000000\"/><a:srgbClr val=\"FFFFFF\"/></a:duotone><a:alphaModFix amt=\"50000\"/></a:blip>");
        QVector<PictureEffect> bgEffects;
        const auto effectId=simpleBackgroundImageId(effected,&theme,&bgEffects);
        check(effectId=="rId7"&&bgEffects.size()==3,"Native background retains ordered grayscale, duotone and alpha effects");
        QImage bgPixel(1,1,QImage::Format_ARGB32);bgPixel.fill(qRgba(255,0,0,255));
        const auto rendered=applyPictureEffects(bgPixel,bgEffects).convertToFormat(QImage::Format_ARGB32);
        const auto pixel=rendered.pixel(0,0);
        check(qAlpha(pixel)==128&&qRed(pixel)==qGreen(pixel)&&qGreen(pixel)==qBlue(pixel),
              "Background effects produce grayscale pixels with authored opacity");
        auto unsupportedBg=effected;unsupportedBg.replace("<a:grayscl/>","<a:blur rad=\"10000\"/>");
        check(simpleBackgroundImageId(unsupportedBg,&theme,&bgEffects).isEmpty(),"Unsupported background effect remains explicit");
        check(simpleBackgroundImageId(imageBg,&theme,&bgEffects)=="rId7"&&bgEffects.isEmpty(),"Plain background clears prior effects");
        auto tiled=imageBg;tiled.replace("<a:stretch><a:fillRect/></a:stretch>","<a:tile/>");
        check(simpleBackgroundImageId(tiled).isEmpty(),"Unsupported tiled background remains unresolved");
        auto external=imageBg;external.replace("r:embed","r:link");
        check(simpleBackgroundImageId(external).isEmpty(),"External background image is never requested");
        const auto shade=solidBackground(bg("<a:solidFill><a:srgbClr val=\"80A0C0\"><a:shade val=\"50000\"/></a:srgbClr></a:solidFill>"),theme);
        check(shade.color==QColor("#405060")&&shade.warning.isEmpty(),"Opaque native background honors DrawingML shade");
        const auto tint=solidBackground(bg("<a:solidFill><a:srgbClr val=\"000000\"><a:tint val=\"50000\"/></a:srgbClr></a:solidFill>"),theme);
        check(tint.color.isValid()&&qAbs(tint.color.red()-128)<=1&&tint.warning.isEmpty(),"Opaque native background honors DrawingML tint");
        const auto translucent=solidBackground(bg("<a:solidFill><a:srgbClr val=\"80A0C0\"><a:alpha val=\"50000\"/></a:srgbClr></a:solidFill>"),theme);
        check(!translucent.color.isValid()&&!translucent.warning.isEmpty(),"Translucent page background remains explicit unsupported case");
        {
            const QByteArray effectXml="<a:blip xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\"><a:biLevel thresh=\"25000\"/></a:blip>";
            QXmlStreamReader reader(effectXml);reader.readNextStartElement();bool unsupported=false;
            const auto effects=readPictureEffects(reader,theme,&unsupported);
            check(!unsupported&&effects.size()==1&&effects.first().kind==PictureEffect::BiLevel&&effects.first().amount==25000,
                  "Parse reference-deck DrawingML BiLevel threshold");
            QImage source(2,1,QImage::Format_ARGB32);
            source.setPixel(0,0,qRgba(63,63,63,255));source.setPixel(1,0,qRgba(64,64,64,128));
            const auto result=applyPictureEffects(source,effects).convertToFormat(QImage::Format_ARGB32);
            check(qRed(result.pixel(0,0))==0&&qRed(result.pixel(1,0))==255&&qAlpha(result.pixel(1,0))==128,
                  "BiLevel threshold preserves alpha and switches at authored luminance");
            QXmlStreamReader invalid(QByteArray("<a:blip xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\"><a:biLevel thresh=\"150000\"/></a:blip>"));
            invalid.readNextStartElement();unsupported=false;
            check(readPictureEffects(invalid,theme,&unsupported).isEmpty()&&unsupported,"Reject invalid BiLevel threshold");
        }
        {
            const QByteArray gradientXml=R"XML(<a:gradFill xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main"><a:gsLst><a:gs pos="0"><a:srgbClr val="FFFFFF"><a:lumMod val="95000"/></a:srgbClr></a:gs><a:gs pos="46000"><a:srgbClr val="FFFFFF"/></a:gs><a:gs pos="100000"><a:srgbClr val="FFFFFF"><a:alpha val="0"/></a:srgbClr></a:gs></a:gsLst><a:lin ang="5400000" scaled="1"/></a:gradFill>)XML";
            QXmlStreamReader reader(gradientXml);reader.readNextStartElement();bool supported=false;
            const auto gradient=readLinearShapeFill(reader,theme,&supported);
            check(supported&&gradient.stops.size()==3&&gradient.angle==5400000&&gradient.scaled&&
                  gradient.stops.first().second.red()==242&&gradient.stops.last().second.alpha()==0,
                  "Reference linear gradient preserves color transforms and transparent final stop");
            SceneNode before,after;before.gradient=gradient;after=before;
            check(sameMorphAppearance(before,after),"Identical linear gradient retains Morph appearance");
            after.gradient.angle=0;
            check(!sameMorphAppearance(before,after),"Changed gradient direction does not reuse old Morph appearance");
        }
        {
            const QByteArray xml=R"XML(<a:outerShdw xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main" blurRad="50800" dist="38100" dir="2700000" algn="tl" rotWithShape="0"><a:prstClr val="black"><a:alpha val="40000"/></a:prstClr></a:outerShdw>)XML";
            QXmlStreamReader reader(xml);reader.readNextStartElement();bool supported=false;
            const auto shadow=readPictureShadow(reader,theme,&supported);
            check(supported&&shadow.blur==50800&&shadow.distance==38100&&shadow.direction==2700000&&!shadow.rotate&&shadow.color.alpha()==102,
                  "Reference picture shadow resolves blur offset and alpha");
            SceneNode a,b;a.shadow=shadow;b=a;
            check(sameMorphAppearance(a,b),"Identical picture shadow retains Morph appearance");
            b.shadow.distance=0;
            check(!sameMorphAppearance(a,b),"Changed shadow requires independent Morph appearance");
        }
        {
            SceneNode a,b;a.geometry=b.geometry="roundRect";
            a.roundRectAdjust=.5;b.roundRectAdjust=.13429;
            check(!sameMorphAppearance(a,b),"Rounded rectangle adjustment participates in Morph appearance");
            b.roundRectAdjust=a.roundRectAdjust;
            check(sameMorphAppearance(a,b),"Equal rounded rectangles retain Morph appearance");
        }
        const auto unsupported=inheritedBackground(bg("<a:gradFill/>"),layout,master,theme);
        check(unsupported.present&&!unsupported.color.isValid()&&!unsupported.warning.isEmpty(),"Unsupported explicit background is not mistaken for inherited solid color");
    }
    const QByteArray slidePush=R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:p14="http://schemas.microsoft.com/office/powerpoint/2010/main"><p:cSld><p:spTree/></p:cSld><p:transition p14:dur="750"><p:push dir="l"/></p:transition></p:sld>)XML";
    const auto directPush=dung::pptmodel::readNativeTransition(slidePush);
    check(directPush.present&&directPush.supported&&directPush.plan.kind==slideshow::TransitionKind::Push&&
          directPush.plan.dx==1&&directPush.plan.dy==0&&directPush.plan.durationMs==750,
          "Native slide transition decodes push direction and exact duration");
    // Verify that Cover and Pull retain their own kind and directional
    // semantics instead of being silently translated to Push or Fade.
    const QList<QPair<QByteArray,QPoint>> nativeDirections{
        {"l",QPoint(1,0)},{"r",QPoint(-1,0)},{"u",QPoint(0,1)},{"d",QPoint(0,-1)},
        {"lu",QPoint(1,1)},{"ru",QPoint(-1,1)},{"ld",QPoint(1,-1)},{"rd",QPoint(-1,-1)}
    };
    for(const auto& name:{QByteArray("cover"),QByteArray("pull")}){
        const auto kind=name=="cover"?slideshow::TransitionKind::Cover:slideshow::TransitionKind::Pull;
        for(const auto& direction:nativeDirections){
            auto xml=slidePush;xml.replace("p:push",QByteArray("p:")+name);
            xml.replace("dir=\"l\"",QByteArray("dir=\"")+direction.first+"\"");
            const auto decoded=dung::pptmodel::readNativeTransition(xml);
            check(decoded.present&&decoded.supported&&decoded.plan.kind==kind&&
                  decoded.plan.dx==direction.second.x()&&decoded.plan.dy==direction.second.y()&&
                  decoded.plan.durationMs==750,"Native Cover/Pull preserves direction and duration");
        }
        auto xml=slidePush;xml.replace("p:push",QByteArray("p:")+name);
        xml.replace("dir=\"l\"","dir=\"invalid\"");
        check(!dung::pptmodel::readNativeTransition(xml).supported,
              "Native Cover/Pull rejects invalid direction");
    }
    // Distinct colors at each edge detect an accidental Push implementation
    // even when both transitions have the correct start and end frames.
    {
        QImage oldFrame(80,40,QImage::Format_ARGB32_Premultiplied);
        QImage newFrame(oldFrame.size(),oldFrame.format());
        oldFrame.fill(Qt::red);newFrame.fill(Qt::blue);
        {QPainter p(&oldFrame);p.fillRect(0,0,20,40,Qt::yellow);}
        {QPainter p(&newFrame);p.fillRect(60,0,20,40,Qt::green);}
        auto render=[&](slideshow::TransitionKind kind,int dx,int dy,qreal progress){
            QImage frame(oldFrame.size(),oldFrame.format());frame.fill(Qt::black);
            QPainter p(&frame);
            slideshow::paintTransition(p,QRectF(frame.rect()),oldFrame,newFrame,{kind,750,dx,dy},progress);
            p.end();return frame;
        };
        using K=slideshow::TransitionKind;
        for(const auto kind:{K::Cover,K::Pull})for(const auto& dir:nativeDirections){
            check(render(kind,dir.second.x(),dir.second.y(),0)==oldFrame&&
                  render(kind,dir.second.x(),dir.second.y(),1)==newFrame,
                  "Cover/Pull render exact start and end pixels in every direction");
        }
        const auto cover=render(K::Cover,1,0,.5);
        const auto pull=render(K::Pull,1,0,.5);
        const auto push=render(K::Push,1,0,.5);
        check(cover.pixelColor(10,20)==QColor(Qt::yellow)&&cover.pixelColor(50,20)==QColor(Qt::blue)&&
              cover!=push,"Cover keeps the outgoing slide stationary");
        check(pull.pixelColor(10,20)==QColor(Qt::red)&&pull.pixelColor(70,20)==QColor(Qt::green)&&
              pull!=push,"Pull keeps the incoming slide stationary");
        const auto diagonalCover=render(K::Cover,1,1,.5);
        const auto diagonalPull=render(K::Pull,1,1,.5);
        check(diagonalCover.pixelColor(10,10)==QColor(Qt::yellow)&&
              diagonalCover.pixelColor(50,30)==QColor(Qt::blue),
              "Diagonal Cover reveals only the overlapping incoming region");
        check(diagonalPull.pixelColor(10,10)==QColor(Qt::red)&&
              diagonalPull.pixelColor(70,30)==QColor(Qt::green),
              "Diagonal Pull exposes the stationary incoming slide");
    }
    // Round-trip all authored Cover/Pull variants without an engine conversion.
    const QList<QPair<Effect,QPoint>> authoredDirections{
        {Effect::CoverLeft,QPoint(1,0)},
        {Effect::CoverRight,QPoint(-1,0)},
        {Effect::CoverUp,QPoint(0,1)},
        {Effect::CoverDown,QPoint(0,-1)},
        {Effect::CoverLeftUp,QPoint(1,1)},
        {Effect::CoverRightUp,QPoint(-1,1)},
        {Effect::CoverLeftDown,QPoint(1,-1)},
        {Effect::CoverRightDown,QPoint(-1,-1)},
        {Effect::PullLeft,QPoint(1,0)},
        {Effect::PullRight,QPoint(-1,0)},
        {Effect::PullUp,QPoint(0,1)},
        {Effect::PullDown,QPoint(0,-1)},
        {Effect::PullLeftUp,QPoint(1,1)},
        {Effect::PullRightUp,QPoint(-1,1)},
        {Effect::PullLeftDown,QPoint(1,-1)},
        {Effect::PullRightDown,QPoint(-1,-1)}
    };
    for(const auto& item:authoredDirections){
        Options options;options.effect=item.first;options.speed=1;
        QByteArray patched;
        const bool written=patchXml(slidePush,options,&patched).ok;
        const auto decoded=dung::pptmodel::readNativeTransition(patched);
        const bool cover=(int(item.first)>=int(Effect::CoverLeft)&&int(item.first)<=int(Effect::CoverDown))||
                         (int(item.first)>=int(Effect::CoverLeftUp)&&int(item.first)<=int(Effect::CoverRightDown));
        check(written&&decoded.present&&decoded.supported&&
              decoded.plan.kind==(cover?slideshow::TransitionKind::Cover:slideshow::TransitionKind::Pull)&&
              decoded.plan.dx==item.second.x()&&decoded.plan.dy==item.second.y(),
              "Cover/Pull authoring round trip preserves kind and direction");
    }
    {
        auto xml=slidePush;xml.replace("<p:push dir=\"l\"/>","<p:dissolve/>");
        const auto decoded=dung::pptmodel::readNativeTransition(xml);
        using K=slideshow::TransitionKind;
        check(decoded.present&&decoded.supported&&decoded.plan.kind==K::Dissolve&&decoded.plan.durationMs==750,
              "Native OOXML Dissolve preserves duration");
        Options options;options.effect=Effect::Dissolve;
        QByteArray authored;
        const bool written=patchXml(slidePush,options,&authored).ok;
        const auto roundTrip=dung::pptmodel::readNativeTransition(authored);
        check(written&&roundTrip.supported&&roundTrip.plan.kind==K::Dissolve,
              "Dissolve authoring round trip preserves effect");
        QImage before(64,64,QImage::Format_ARGB32_Premultiplied),after(before.size(),before.format());
        before.fill(Qt::red);after.fill(Qt::blue);
        auto render=[&](qreal progress){
            QImage frame(before.size(),before.format());frame.fill(Qt::black);
            QPainter painter(&frame);
            slideshow::paintTransition(painter,QRectF(frame.rect()),before,after,{K::Dissolve,750,0,0},progress);
            painter.end();return frame;
        };
        check(render(0)==before&&render(1)==after,"Dissolve exact endpoint pixels");
        const auto mid=render(.5),quarter=render(.25);
        int red=0,blue=0;bool monotonic=true;
        for(int y=0;y<64;++y)for(int x=0;x<64;++x){
            const auto pixel=mid.pixelColor(x,y);
            red+=pixel==QColor(Qt::red);blue+=pixel==QColor(Qt::blue);
            if(quarter.pixelColor(x,y)==QColor(Qt::blue)&&pixel!=QColor(Qt::blue))monotonic=false;
        }
        check(red==2048&&blue==2048,"Dissolve midpoint reveals exactly half of the cells");
        check(mid==render(.5)&&monotonic,"Dissolve is deterministic and never hides a revealed cell");
    }
    {
        using K=slideshow::TransitionKind;
        struct GeometryCase {const char* effect;K kind;int dx,dy,spokes;};
        const GeometryCase cases[]{
            {"<p:circle/>",K::Circle,0,0,4},{"<p:diamond/>",K::Diamond,0,0,4},
            {"<p:blinds dir=\"horz\"/>",K::Blinds,0,0,4},{"<p:blinds dir=\"vert\"/>",K::Blinds,1,0,4},
            {"<p:checker dir=\"horz\"/>",K::Checkerboard,1,0,4},{"<p:checker dir=\"vert\"/>",K::Checkerboard,0,0,4},
            {"<p:split orient=\"vert\" dir=\"out\"/>",K::Split,1,0,4},
            {"<p:split orient=\"horz\" dir=\"in\"/>",K::Split,0,-1,4},
            {"<p:wheel/>",K::Wheel,0,0,4},{"<p:wheel spokes=\"1\"/>",K::Wheel,0,0,1},
            {"<p:wheel spokes=\"2\"/>",K::Wheel,0,0,2},{"<p:wheel spokes=\"3\"/>",K::Wheel,0,0,3},
            {"<p:wheel spokes=\"8\"/>",K::Wheel,0,0,8}
        };
        for(const auto& item:cases){
            auto xml=slidePush;xml.replace("<p:push dir=\"l\"/>",item.effect);
            const auto decoded=dung::pptmodel::readNativeTransition(xml);
            check(decoded.present&&decoded.supported&&decoded.plan.kind==item.kind&&decoded.plan.dx==item.dx&&
                  decoded.plan.dy==item.dy&&decoded.plan.spokes==item.spokes&&decoded.plan.durationMs==750,
                  "Native geometric transition decodes exact parameters");
        }
        for(const auto* effect:{"<p:wheel spokes=\"0\"/>","<p:wheel spokes=\"999\"/>","<p:split dir=\"bad\"/>","<p:blinds dir=\"bad\"/>"}){
            auto xml=slidePush;xml.replace("<p:push dir=\"l\"/>",effect);
            check(!dung::pptmodel::readNativeTransition(xml).supported,"Reject invalid geometric transition parameters");
        }
    }
    {
        using K=slideshow::TransitionKind;
        struct AuthorCase {Effect effect;K kind;int dx,dy,spokes;};
        const AuthorCase cases[]{
            {Effect::SplitHorizontalOut,K::Split,0,0,4},
            {Effect::SplitHorizontalIn,K::Split,0,-1,4},
            {Effect::SplitVerticalOut,K::Split,1,0,4},
            {Effect::SplitVerticalIn,K::Split,1,-1,4},
            {Effect::BlindsHorizontal,K::Blinds,0,0,4},
            {Effect::BlindsVertical,K::Blinds,1,0,4},
            {Effect::CheckerHorizontal,K::Checkerboard,1,0,4},
            {Effect::CheckerVertical,K::Checkerboard,0,0,4},
            {Effect::Circle,K::Circle,0,0,4},
            {Effect::Diamond,K::Diamond,0,0,4},
            {Effect::Wheel1,K::Wheel,0,0,1},
            {Effect::Wheel2,K::Wheel,0,0,2},
            {Effect::Wheel3,K::Wheel,0,0,3},
            {Effect::Wheel4,K::Wheel,0,0,4},
            {Effect::Wheel8,K::Wheel,0,0,8}
        };
        for(const auto& item:cases){
            Options options;options.effect=item.effect;
            QByteArray patched;
            const bool written=patchXml(slidePush,options,&patched).ok;
            const auto decoded=dung::pptmodel::readNativeTransition(patched);
            check(written&&decoded.supported&&decoded.plan.kind==item.kind&&
                  decoded.plan.dx==item.dx&&decoded.plan.dy==item.dy&&decoded.plan.spokes==item.spokes,
                  "Geometric transition authoring round trip");
        }
    }
    {
        Options options;options.effect=Effect::CoverRightUp;options.speed=2;
        QByteArray authored,switched,removed;
        const bool ok=patchXml(slidePush,options,&authored).ok;
        const auto decoded=dung::pptmodel::readNativeTransition(authored);
        check(ok&&decoded.supported&&decoded.plan.durationMs==250&&authored.contains("<p:cSld><p:spTree/></p:cSld>"),
              "Known existing duration is replaced by explicitly selected speed without altering slide content");
        options.effect=Effect::Wheel8;
        const bool replaced=ok&&patchXml(authored,options,&switched).ok;
        check(replaced&&dung::pptmodel::readNativeTransition(switched).plan.spokes==8,
              "Replace an authored diagonal Cover with Wheel");
        options.effect=Effect::None;
        check(replaced&&patchXml(switched,options,&removed).ok&&!dung::pptmodel::readNativeTransition(removed).present,
              "Remove authored geometric transition");
        auto unsafe=slidePush;unsafe.replace("dir=\"l\"","dir=\"l\" unsupported=\"1\"");
        QByteArray unchanged="sentinel";
        check(!patchXml(unsafe,options,&unchanged).ok&&unchanged=="sentinel",
              "Unknown old effect attributes remain protected");
        unsafe=slidePush;unsafe.replace("p14:dur=\"750\"","p14:dur=\"invalid\"");
        check(!patchXml(unsafe,options,&unchanged).ok&&unchanged=="sentinel",
              "Invalid old duration remains protected");
    }
    const QByteArray slideFallback=R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:mc="http://schemas.openxmlformats.org/markup-compatibility/2006" xmlns:x="urn:unknown"><mc:AlternateContent><mc:Choice Requires="x"><p:transition><x:unknown/></p:transition></mc:Choice><mc:Fallback><p:transition spd="fast"><p:wipe dir="d"/></p:transition></mc:Fallback></mc:AlternateContent></p:sld>)XML";
    const auto declaredFallback=dung::pptmodel::readNativeTransition(slideFallback);
    check(declaredFallback.present&&declaredFallback.supported&&declaredFallback.plan.kind==slideshow::TransitionKind::Wipe&&
          declaredFallback.plan.dy==-1&&declaredFallback.plan.durationMs==250,
          "Native slide transition reads declared compatibility fallback");
    auto unsupportedTransition=slidePush;unsupportedTransition.replace("p:push","p:randomBar");
    const auto unsupportedPlan=dung::pptmodel::readNativeTransition(unsupportedTransition);
    check(unsupportedPlan.present&&!unsupportedPlan.supported,
          "Native unknown transition remains unsupported instead of becoming Fade");
    dung::pptmodel::SlideScene nativeFrom,nativeTo;
    dung::pptmodel::SceneNode nativeA,nativeB;
    nativeA.id=10;nativeA.kind="pic";nativeA.creationId="{A}";nativeA.hasTransform=true;
    nativeA.bounds=QRectF(0,0,100,200);nativeA.rotation=350;nativeA.mediaPart="ppt/media/image1.png";
    nativeB=nativeA;nativeB.id=23;nativeB.bounds=QRectF(200,100,300,400);nativeB.rotation=10;
    nativeFrom.nodes.append(nativeA);nativeTo.nodes.append(nativeB);
    const auto sceneFrom=dung::pptmodel::morphSceneObjects(nativeFrom),sceneTo=dung::pptmodel::morphSceneObjects(nativeTo);
    const auto nativePairs=slideshow::matchMorphObjects(sceneFrom,sceneTo);
    const auto nativePose=slideshow::morphPose(&sceneFrom.first(),&sceneTo.first(),0.5);
    check(nativePairs.size()==1&&nativePairs[0].from==0&&nativePairs[0].to==0&&
          nativePose.bounds==QRectF(100,50,200,300)&&qAbs(nativePose.rotation-360)<0.001&&
          dung::pptmodel::sameMorphAppearance(nativeA,nativeB),
          "Native retained scene Morph matches creation ID and interpolates nonuniform size and shortest rotation");
    nativeB.mediaPart="ppt/media/image2.png";
    check(!dung::pptmodel::sameMorphAppearance(nativeA,nativeB),
          "Native scene Morph distinguishes changed picture appearance");
    // Inventory remains independent of LibreOffice preset names and preserves
    // timing conditions and motion paths even before they are executable.
    const QByteArray timingXml=R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main"><p:timing><p:tnLst><p:par><p:cTn id="2" presetClass="entr" presetID="31" nodeType="withEffect"><p:stCondLst><p:cond delay="125"/></p:stCondLst><p:childTnLst><p:animEffect transition="in" filter="wipe(left)"><p:cBhvr><p:cTn id="3" dur="700"/><p:tgtEl><p:spTgt spid="42"/></p:tgtEl></p:cBhvr></p:animEffect><p:animMotion path="M 0 0 L 1 1 E"><p:cBhvr><p:cTn id="4" dur="900"/><p:tgtEl><p:spTgt spid="42"/></p:tgtEl></p:cBhvr></p:animMotion></p:childTnLst></p:cTn></p:par></p:tnLst></p:timing></p:sld>)XML";
    dung::pptmodel::TimingTree timingTree;
    const bool parsedTiming=dung::pptmodel::readTimingTree(timingXml,&timingTree);
    check(parsedTiming&&timingTree.present&&timingTree.effects.size()==1&&
          timingTree.effects[0].nodeType=="withEffect"&&timingTree.effects[0].behaviours.size()==2&&
          timingTree.effects[0].behaviours[0].shapeId==42&&timingTree.effects[0].behaviours[0].duration=="700"&&
          timingTree.effects[0].behaviours[0].filter=="wipe(left)"&&
          timingTree.effects[0].behaviours[1].path=="M 0 0 L 1 1 E",
          "Native timing tree preserves independent behaviour channels and shape targets");
    check(!dung::pptmodel::readTimingTree(QByteArray("<!DOCTYPE sld><sld/>"),&timingTree),
          "Native timing parser rejects DTD");
    {
    // Main sequence: automatic entrance, click spin, then grow with a delay.
    const QByteArray scheduleHead=R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main"><p:timing><p:tnLst><p:par><p:cTn id="1" nodeType="tmRoot"><p:childTnLst><p:seq><p:cTn id="2" nodeType="mainSeq"><p:childTnLst>)XML";
    const QByteArray scheduleTail=R"XML(</p:childTnLst></p:cTn></p:seq></p:childTnLst></p:cTn></p:par></p:tnLst></p:timing></p:sld>)XML";
    auto groupXml=[](bool automatic,const QByteArray& effects){
        return QByteArray("<p:par><p:cTn><p:stCondLst><p:cond delay=\"indefinite\"/>")+
            (automatic?QByteArray("<p:cond evt=\"onBegin\" delay=\"0\"><p:tn val=\"2\"/></p:cond>"):QByteArray())+
            "</p:stCondLst><p:childTnLst>"+effects+"</p:childTnLst></p:cTn></p:par>";
    };
    auto wrapEffect=[](const QByteArray& type,const QByteArray& cls,int delay,const QByteArray& leaf){
        return QByteArray("<p:par><p:cTn><p:stCondLst><p:cond delay=\"")+QByteArray::number(delay)+
            "\"/></p:stCondLst><p:childTnLst><p:par><p:cTn nodeType=\""+type+"\" presetClass=\""+cls+
            "\" fill=\"hold\"><p:childTnLst>"+leaf+"</p:childTnLst></p:cTn></p:par></p:childTnLst></p:cTn></p:par>";
    };
    const QByteArray appear=R"XML(<p:set><p:cBhvr><p:cTn dur="1"/><p:tgtEl><p:spTgt spid="42"/></p:tgtEl><p:attrNameLst><p:attrName>style.visibility</p:attrName></p:attrNameLst></p:cBhvr><p:to><p:strVal val="visible"/></p:to></p:set>)XML";
    const QByteArray spin=R"XML(<p:animRot by="5400000"><p:cBhvr><p:cTn dur="500" fill="hold"/><p:tgtEl><p:spTgt spid="42"/></p:tgtEl></p:cBhvr></p:animRot>)XML";
    const QByteArray grow=R"XML(<p:animScale><p:cBhvr><p:cTn dur="300" autoRev="1" fill="hold"/><p:tgtEl><p:spTgt spid="43"/></p:tgtEl></p:cBhvr><p:by x="150000" y="50%"/></p:animScale>)XML";
    const auto scheduleXml=scheduleHead+groupXml(true,wrapEffect("withEffect","entr",0,appear))+
        groupXml(false,wrapEffect("clickEffect","emph",0,spin)+wrapEffect("afterEffect","emph",500,grow))+scheduleTail;
    dung::pptmodel::TimingTree scheduleTree;
    QVector<dung::pptmodel::AnimationGroup> groups;
    const bool compiledSchedule=dung::pptmodel::readTimingTree(scheduleXml,&scheduleTree)&&dung::pptmodel::compileAnimationGroups(scheduleTree,&groups);
    check(compiledSchedule&&groups.size()==2&&groups[0].automatic&&!groups[1].automatic&&
          groups[1].effects.size()==2&&groups[1].effects[0].rotationBy==90&&groups[1].effects[0].hold&&
          groups[1].effects[1].scaleX==1.5&&groups[1].effects[1].scaleY==0.5&&
          groups[1].effects[1].autoReverse&&groups[1].effects[1].durationMs==600&&groups[1].span==1100,
          "Native schedule compiles automatic and click groups with relative Spin, Grow/Shrink and auto reverse");
    QPainterPath nativeMotion;
    check(dung::pptmodel::parseMotionPath("M 0 0 L 0.5 0 l 0 0.5 E",&nativeMotion)&&
          QLineF(dung::pptmodel::sampleMotionPath(nativeMotion,QSizeF(1000,500),1),QPointF(500,250)).length()<0.01&&
          QLineF(dung::pptmodel::sampleMotionPath(nativeMotion,QSizeF(1000,500),0.5),QPointF(375,0)).length()<0.01,
          "Native path follows relative line commands at constant slide-space distance");
    check(dung::pptmodel::parseMotionPath("M 0 0 C 0 0.5 0.5 0.5 0.5 0 Z E",&nativeMotion)&&
          QLineF(dung::pptmodel::sampleMotionPath(nativeMotion,QSizeF(1000,500),1),QPointF()).length()<0.01,
          "Native motion supports cubic and closed paths");
    check(!dung::pptmodel::parseMotionPath("M 0 0 Q 0.5 0.5 E",&nativeMotion)&&
          !dung::pptmodel::parseMotionPath("M 0 0 L 0.5 0",&nativeMotion),
          "Native motion rejects unknown commands and missing end");
    {
        using namespace dung::pptmodel;
        PreparedMotionPath prepared;
        const QSizeF page(1600,900);
        for(const QString& source:{QStringLiteral("M 0 0 L 0.5 0 l 0 0.5 Z E"),
                                   QStringLiteral("M 0.1 0.2 L 0.1 0.2 L 0.6 0.4 E"),
                                   QStringLiteral("M 0 0 C 0 0.5 0.5 0.5 0.5 0 Z E")}){
            QPainterPath path;
            const bool parsed=parseMotionPath(source,&path);
            check(parsed,"Prepared motion fixture parses");
            if(!parsed)continue;
            prepared.prepare(path,page);
            check((source.contains(" C ") ? prepared.vertices.isEmpty():prepared.vertices.size()>1),
                  "Straight motion uses cached segments, Bezier uses exact Qt solver");
            bool matches=true;
            for(int i=-10;i<=110;++i){
                const qreal t=i/100.;
                if(QLineF(prepared.sample(t),sampleMotionPath(path,page,t)).length()>0.01)matches=false;
            }
            check(matches,"Prepared motion matches original arc-length solver including endpoints");
        }
        QPainterPath path;
        parseMotionPath("M 0 0 L 0.5 0 L 0.5 0.5 E",&path);
        prepared.prepare(path,QSizeF(1000,500));
        check(QLineF(prepared.sample(0.5),QPointF(375,0)).length()<0.01,
              "Reused motion cache updates to the current slide dimensions");
    }
    const QByteArray motion=R"XML(<p:animMotion origin="layout" pathEditMode="relative" path="M 0 0 L 0.5 0 E"><p:cBhvr><p:cTn dur="600" fill="hold"/><p:tgtEl><p:spTgt spid="42"/></p:tgtEl></p:cBhvr></p:animMotion>)XML";
    const auto motionXml=scheduleHead+groupXml(false,wrapEffect("clickEffect","path",0,motion))+scheduleTail;
    check(dung::pptmodel::readTimingTree(motionXml,&scheduleTree)&&
          dung::pptmodel::compileAnimationGroups(scheduleTree,&groups)&&groups.size()==1&&
          groups[0].effects.size()==1&&groups[0].effects[0].motion&&groups[0].span==600,
          "Native motion path is scheduled as a click effect");
    {
        auto sameGrow=grow;sameGrow.replace("spid=\"43\"","spid=\"42\"");
        const auto compound=scheduleHead+groupXml(false,
            wrapEffect("clickEffect","emph",0,spin)+
            wrapEffect("withEffect","emph",0,sameGrow)+
            wrapEffect("withEffect","path",100,motion))+scheduleTail;
        const bool compiled=dung::pptmodel::readTimingTree(compound,&scheduleTree)&&
            dung::pptmodel::compileAnimationGroups(scheduleTree,&groups);
        check(compiled&&groups.size()==1&&groups[0].effects.size()==3&&groups[0].span==700&&
              groups[0].effects[0].shapeId==42&&groups[0].effects[0].rotationBy==90&&
              groups[0].effects[1].shapeId==42&&groups[0].effects[1].scaleX==1.5&&
              groups[0].effects[1].autoReverse&&groups[0].effects[2].shapeId==42&&
              groups[0].effects[2].motion&&groups[0].effects[2].startMs==100,
              "Compound native Spin Grow and Motion Path preserve shared target and independent timing");
        const auto sequential=scheduleHead+groupXml(false,
            wrapEffect("clickEffect","emph",0,spin)+wrapEffect("afterEffect","emph",500,sameGrow))+scheduleTail;
        check(dung::pptmodel::readTimingTree(sequential,&scheduleTree)&&
              dung::pptmodel::compileAnimationGroups(scheduleTree,&groups)&&groups.size()==1&&
              groups[0].effects.size()==2&&groups[0].span==1100,
              "Same-object sequential emphasis retains independent delays");
        const auto combined=scheduleHead+groupXml(false,
            wrapEffect("clickEffect","entr",0,appear)+wrapEffect("withEffect","emph",0,spin)+
            wrapEffect("withEffect","path",100,motion))+scheduleTail;
        check(dung::pptmodel::readTimingTree(combined,&scheduleTree)&&
              dung::pptmodel::compileAnimationGroups(scheduleTree,&groups)&&groups.size()==1&&
              groups[0].effects.size()==3&&!groups[0].effects[0].emphasis&&
              !groups[0].effects[0].exit&&groups[0].effects[1].rotationBy==90&&
              groups[0].effects[2].motion&&groups[0].span==700,
              "Entrance combines with Spin and delayed Motion Path");
        const auto reordered=scheduleHead+groupXml(false,
            wrapEffect("clickEffect","emph",0,spin)+wrapEffect("withEffect","entr",100,appear))+scheduleTail;
        check(dung::pptmodel::readTimingTree(reordered,&scheduleTree)&&
              dung::pptmodel::compileAnimationGroups(scheduleTree,&groups)&&groups.size()==1&&
              groups[0].effects.size()==2&&!groups[0].effects[0].emphasis&&
              groups[0].effects[0].startMs==100&&groups[0].effects[1].emphasis&&groups[0].span==500,
              "Compound schedule establishes visibility before additive channels without losing delays");
        const auto duplicate=scheduleHead+groupXml(false,
            wrapEffect("clickEffect","entr",0,appear)+wrapEffect("afterEffect","entr",200,appear))+scheduleTail;
        check(dung::pptmodel::readTimingTree(duplicate,&scheduleTree)&&
              !dung::pptmodel::compileAnimationGroups(scheduleTree,&groups),
              "Reject multiple visibility effects in the same group");
    }
    // Numeric and formula zero keyframes must produce the same native Zoom.
    auto zoomLeaf=[](const QByteArray& property,bool exit,bool numeric){
        const QByteArray zero=numeric?QByteArray("<p:fltVal val=\"0\"/>"):QByteArray("<p:strVal val=\"0\"/>");
        const QByteArray original="<p:strVal val=\"#"+property+"\"/>";
        return QByteArray("<p:anim calcmode=\"lin\" valueType=\"num\"><p:cBhvr><p:cTn dur=\"600\"/><p:tgtEl><p:spTgt spid=\"42\"/></p:tgtEl><p:attrNameLst><p:attrName>")+property+
            "</p:attrName></p:attrNameLst></p:cBhvr><p:tavLst><p:tav tm=\"0\"><p:val>"+(exit?original:zero)+
            "</p:val></p:tav><p:tav tm=\"100000\"><p:val>"+(exit?zero:original)+"</p:val></p:tav></p:tavLst></p:anim>";
    };
    auto disappear=appear;
    disappear.replace("val=\"visible\"","val=\"hidden\"");
    disappear.replace("<p:cTn dur=\"1\"/>","<p:cTn dur=\"1\"><p:stCondLst><p:cond delay=\"600\"/></p:stCondLst></p:cTn>");
    for(bool exit:{false,true})for(bool numeric:{false,true}){
        const auto zoomXml=scheduleHead+groupXml(false,wrapEffect("clickEffect",exit?"exit":"entr",0,
            (exit?disappear:appear)+zoomLeaf("ppt_w",exit,numeric)+zoomLeaf("ppt_h",exit,numeric)))+scheduleTail;
        check(dung::pptmodel::readTimingTree(zoomXml,&scheduleTree)&&
              dung::pptmodel::compileAnimationGroups(scheduleTree,&groups)&&groups.size()==1&&
              groups[0].effects.size()==1&&groups[0].effects[0].kind==slideshow::TransitionKind::Zoom&&
              groups[0].effects[0].exit==exit&&groups[0].span==600,
              "Native Zoom supports numeric/formula zero and entrance/exit keyframes");
    }
    {
        auto sameGrow=grow;sameGrow.replace("spid=\"43\"","spid=\"42\"");
        const auto exitZoom=disappear+zoomLeaf("ppt_w",true,true)+zoomLeaf("ppt_h",true,true);
        const auto compoundExit=scheduleHead+groupXml(false,
            wrapEffect("clickEffect","exit",0,exitZoom)+wrapEffect("withEffect","emph",0,spin)+
            wrapEffect("withEffect","emph",0,sameGrow)+wrapEffect("withEffect","path",100,motion))+scheduleTail;
        check(dung::pptmodel::readTimingTree(compoundExit,&scheduleTree)&&
              dung::pptmodel::compileAnimationGroups(scheduleTree,&groups)&&groups.size()==1&&
              groups[0].effects.size()==4&&groups[0].effects[0].exit&&
              groups[0].effects[0].kind==slideshow::TransitionKind::Zoom&&
              groups[0].effects[1].rotationBy==90&&groups[0].effects[2].autoReverse&&
              groups[0].effects[3].motion&&groups[0].span==700,
              "Exit combines with Spin Grow and delayed Motion Path");
        const auto twoVisibility=scheduleHead+groupXml(false,
            wrapEffect("clickEffect","entr",0,appear)+wrapEffect("afterEffect","exit",500,exitZoom))+scheduleTail;
        check(dung::pptmodel::readTimingTree(twoVisibility,&scheduleTree)&&
              dung::pptmodel::compileAnimationGroups(scheduleTree,&groups)&&groups.size()==1&&
              groups[0].effects.size()==2&&!groups[0].effects[0].exit&&groups[0].effects[1].exit&&
              groups[0].span==1100,
              "Sequential entrance and exit retain visibility lifecycle");
        const auto lifecycle=scheduleHead+groupXml(false,
            wrapEffect("clickEffect","entr",0,appear)+wrapEffect("afterEffect","emph",100,spin)+
            wrapEffect("afterEffect","exit",600,exitZoom))+scheduleTail;
        check(dung::pptmodel::readTimingTree(lifecycle,&scheduleTree)&&
              dung::pptmodel::compileAnimationGroups(scheduleTree,&groups)&&groups.size()==1&&
              groups[0].effects.size()==3&&!groups[0].effects[0].exit&&
              groups[0].effects[1].emphasis&&groups[0].effects[2].exit&&groups[0].span==1200,
              "Entrance Spin Exit evaluates held emphasis before exit");
        const auto overlap=scheduleHead+groupXml(false,
            wrapEffect("clickEffect","entr",0,appear)+wrapEffect("afterEffect","emph",100,spin)+
            wrapEffect("withEffect","exit",300,exitZoom))+scheduleTail;
        check(dung::pptmodel::readTimingTree(overlap,&scheduleTree)&&
              !dung::pptmodel::compileAnimationGroups(scheduleTree,&groups),
              "Reject overlapping emphasis and exit in a paired visibility lifecycle");
    }
    auto badSchedule=scheduleXml;badSchedule.replace("5400000","not-a-number");
    check(dung::pptmodel::readTimingTree(badSchedule,&scheduleTree)&&!dung::pptmodel::compileAnimationGroups(scheduleTree,&groups),
          "Native schedule rejects invalid rotation instead of silently substituting Fade");
    }
    check(slideshow::visibleSlideIndices({true,false,true,false,true})==QVector<int>({0,2,4})&&
          slideshow::visibleSlideIndices({false,false}).isEmpty(),"slide chooser excludes hidden slides");
    const QByteArray pictureXml=R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main" xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships"><p:cSld><p:spTree><p:pic><p:nvPicPr><p:cNvPr id="42" name="Picture"/></p:nvPicPr><p:blipFill><a:blip r:embed="rId9"/></p:blipFill></p:pic></p:spTree></p:cSld></p:sld>)XML";
    QString pictureRelation;
    check(nativePictureRelationship(pictureXml,42,&pictureRelation).ok&&pictureRelation=="rId9",
          "Native picture edit identifies the embedded relationship by shape ID");
    auto linkedPicture=pictureXml;linkedPicture.replace("r:embed","r:link");
    check(!nativePictureRelationship(linkedPicture,42,&pictureRelation).ok&&
          !nativePictureRelationship(pictureXml,43,&pictureRelation).ok,
          "Native picture edit rejects external links and missing IDs");
    auto svgPicture=pictureXml;svgPicture.replace("<a:blip r:embed=\"rId9\"/>","<a:blip r:embed=\"rId9\"><a:svgBlip/></a:blip>");
    check(!nativePictureRelationship(svgPicture,42,&pictureRelation).ok,
          "Native picture edit rejects SVG fallback replacement");
    const QByteArray shapeBase=R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main"><p:cSld><p:spTree><p:nvGrpSpPr><p:cNvPr id="1" name=""/></p:nvGrpSpPr><p:grpSpPr/><p:extLst/></p:spTree></p:cSld><p:timing/></p:sld>)XML";
    NativeShapeOptions addedShape;addedShape.kind="text";addedShape.text=QStringLiteral("Trần Quốc Tuấn & Đại Việt\nDòng thứ hai");
    addedShape.x=1000;addedShape.y=2000;addedShape.w=3000000;addedShape.h=1000000;
    QByteArray addedXml;
    const auto inserted=patchNativeShapeXml(shapeBase,addedShape,&addedXml);
    QList<NativeTextRun> addedRuns;
    QList<NativeGeometry> addedGeometry;
    check(inserted.ok&&nativeTextRuns(addedXml,&addedRuns).ok&&addedRuns.size()==2&&
          addedRuns[0].text==QStringLiteral("Trần Quốc Tuấn & Đại Việt")&&
          nativeGeometry(addedXml,&addedGeometry).ok&&addedGeometry.size()==1&&addedGeometry[0].shapeId==2&&
          addedXml.indexOf("<p:sp ")<addedXml.indexOf("<p:extLst/>")&&addedXml.contains("<p:timing/>"),
          "Native insertion adds editable Vietnamese text before extension list and preserves timing");
    addedShape.kind="ellipse";addedShape.text.clear();
    QByteArray secondShape;
    check(patchNativeShapeXml(addedXml,addedShape,&secondShape).ok&&nativeGeometry(secondShape,&addedGeometry).ok&&
          addedGeometry.size()==2&&addedGeometry[1].shapeId==3,
          "Native insertion assigns a new object ID without touching previous object");
    QByteArray pictureAdded;
    QString insertedRelation;
    check(patchNativePictureXml(secondShape,addedShape,QStringLiteral("rIdDungPicture1"),&pictureAdded).ok&&
          nativePictureRelationship(pictureAdded,4,&insertedRelation).ok&&insertedRelation=="rIdDungPicture1"&&
          nativeGeometry(pictureAdded,&addedGeometry).ok&&addedGeometry.size()==3&&addedGeometry.last().kind=="pic"&&
          pictureAdded.contains("<p:timing/>"),
          "Native picture insertion preserves existing shapes and timing, assigns independent ID");
    check(!patchNativePictureXml(secondShape,addedShape,QStringLiteral("invalid\"id"),&pictureAdded).ok,
          "Native picture insertion rejects invalid relationship ID");
    const QList<Shape> presetShapes{{1,"Title"},{2,"Text"},{3,"Picture"}};
    QList<Shape> selectedPreset;
    check(selectPresetShapes(presetShapes,{3,1},&selectedPreset).ok&&selectedPreset.size()==2&&
          selectedPreset[0].id==1&&selectedPreset[1].id==3,"preset subset follows slide order");
    check(!selectPresetShapes(presetShapes,{1,1},&selectedPreset).ok&&
          !selectPresetShapes(presetShapes,{99},&selectedPreset).ok&&
          !selectPresetShapes(presetShapes,{},&selectedPreset).ok&&selectedPreset.size()==2,
          "invalid preset selection leaves existing list intact");
    QList<AnimationOptions> presetEffects;
    QList<AnimationTiming> presetTiming;
    check(makeAnimationPreset(presetShapes,AnimationPreset::AppearClickEach,&presetEffects).ok &&
          planAnimation(presetEffects,&presetTiming).ok && presetTiming.size()==3 &&
          presetTiming[0].click==1 && presetTiming[2].click==3 &&
          presetTiming[2].startMs==0 && presetTiming[2].endMs==1 &&
          !presetEffects[0].fade && !presetEffects[1].fade && !presetEffects[2].fade &&
          !presetEffects[2].exit,"preset: instant entrances without fade, one click per object");
    check(makeAnimationPreset(presetShapes,AnimationPreset::ClickEach,&presetEffects).ok &&
          planAnimation(presetEffects,&presetTiming).ok && presetTiming.size()==3 &&
          presetTiming[0].click==1 && presetTiming[2].click==3 &&
          presetEffects[2].shapeId==3 && presetEffects[2].fade,"preset: each object on its own click");
    check(makeAnimationPreset(presetShapes,AnimationPreset::Cascade,&presetEffects).ok &&
          planAnimation(presetEffects,&presetTiming).ok && presetTiming.size()==3 &&
          presetTiming[2].click==1 && presetTiming[2].startMs==1000 &&
          presetTiming[2].endMs==1500,"preset: cascade after one click");
    check(makeAnimationPreset(presetShapes,AnimationPreset::Together,&presetEffects).ok &&
          planAnimation(presetEffects,&presetTiming).ok && presetTiming.size()==3 &&
          presetTiming[2].click==1 && presetTiming[2].startMs==0 &&
          presetTiming[2].endMs==500,"preset: simultaneous after one click");
    QList<Shape> tooMany;for(unsigned i=1;i<=101;++i)tooMany.append(Shape{i,QString::number(i)});
    check(!makeAnimationPreset(tooMany,AnimationPreset::Together,&presetEffects).ok &&
          !makeAnimationPreset({{1,"A"},{1,"B"}},AnimationPreset::Cascade,&presetEffects).ok &&
          !makeAnimationPreset({},AnimationPreset::ClickEach,&presetEffects).ok &&
          !makeAnimationPreset({{0,"Invalid"}},AnimationPreset::Together,&presetEffects).ok &&
          presetEffects.size()==3 && presetEffects[2].trigger==AnimationTrigger::WithPrevious,
          "preset rejects invalid lists without altering previous effects");
    const auto immediate=slideshow::nativeSlideTiming(QByteArray(R"(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main"><p:transition advTm="0" advClick="0"/></p:sld>)"));
    check(immediate.advanceMs==0&&slideshow::nativeAdvanceDelay(immediate.advanceMs,false)==1&&
          slideshow::nativeAdvanceDelay(immediate.advanceMs,true)==0,"explicit zero PPTX delay advances immediately after effects");
    const auto manual=slideshow::nativeSlideTiming(QByteArray(R"(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main"><p:transition/></p:sld>)"));
    check(manual.advanceMs==-1&&slideshow::nativeAdvanceDelay(manual.advanceMs,false)==0,"missing PPTX advance time remains manual");
    const QByteArray nativeMorphWrapper=R"XML(<mc:AlternateContent xmlns:mc="http://schemas.openxmlformats.org/markup-compatibility/2006" xmlns:p14="http://schemas.microsoft.com/office/powerpoint/2010/main" xmlns:p159="http://schemas.microsoft.com/office/powerpoint/2015/09/main"><mc:Choice Requires="p159"><p:transition p14:dur="2000"><p159:morph option="byObject"/></p:transition></mc:Choice><mc:Fallback><p:transition><p:fade/></p:transition></mc:Fallback></mc:AlternateContent>)XML";
    const QByteArray nativeMorphSlide=QByteArray(R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main"><p:cSld><p:spTree><p:sp><p:nvSpPr><p:cNvPr id="2" name="Test"/></p:nvSpPr></p:sp></p:spTree></p:cSld>)XML")+nativeMorphWrapper+"</p:sld>";
    bool timingValid=false;
    const auto morph=slideshow::nativeSlideTiming(nativeMorphSlide,&timingValid);
    check(timingValid,"single timing scan validates well-formed native Morph slide");
    const QByteArray noTiming=R"(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main"><p:cSld/></p:sld>)";
    const auto absentTiming=slideshow::nativeSlideTiming(noTiming,&timingValid);
    check(timingValid&&absentTiming.morphMs==-1&&absentTiming.advanceMs==-1,
          "valid slide without timing is distinct from failed XML scan");
    slideshow::nativeSlideTiming(nativeMorphSlide.chopped(8),&timingValid);
    check(!timingValid,"truncated Morph XML fails import timing verification");
    slideshow::nativeSlideTiming(QByteArray("<notSlide/>"),&timingValid);
    check(!timingValid,"unexpected root fails import timing verification");
    slideshow::nativeSlideTiming(QByteArray("<!DOCTYPE sld>")+noTiming,&timingValid);
    check(!timingValid,"DTD is rejected during shared timing verification");
    QByteArray morphWithAnimation;
    check(patchAnimationXml(nativeMorphSlide,AnimationOptions{2,true,500},&morphWithAnimation).ok&&
          morphWithAnimation.contains(nativeMorphWrapper)&&slideshow::nativeSlideTiming(morphWithAnimation).morphMs==2000,
          "Adding an entrance to a native Morph slide preserves its original transition bytes");
    check(morph.morphMs==2000&&morph.advanceMs==-1,"original Morph choice is distinguished from fallback Fade");
    const auto morphSource=QByteArray(R"(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main" xmlns:a16="http://schemas.microsoft.com/office/drawing/2014/main"><p:cSld><p:spTree><p:sp><p:nvSpPr><p:cNvPr id="2" name="Title"><a:extLst><a:ext><a16:creationId id="{A}"/></a:ext></a:extLst></p:cNvPr></p:nvSpPr><p:spPr><a:xfrm rot="5400000"><a:off x="-300" y="100"/><a:ext cx="200" cy="400"/></a:xfrm></p:spPr><p:txBody><a:p><a:r><a:t>Title</a:t></a:r></a:p></p:txBody></p:sp></p:spTree></p:cSld></p:sld>)");
    auto morphDest=morphSource; morphDest.replace("x=\"-300\"","x=\"300\"").replace("cx=\"200\"","cx=\"400\"").replace("rot=\"5400000\"","rot=\"0\"");
    QVector<slideshow::MorphObject> from,to;
    const bool parsedMorph=slideshow::morphObjects(morphSource,&from)&&slideshow::morphObjects(morphDest,&to);
    check(parsedMorph&&from.size()==1&&to.size()==1&&from[0].creationId=="{A}"&&from[0].text=="Title"&&from[0].bounds.x()==-300,"Morph reads durable ID, text and off-slide geometry");
    if(parsedMorph&&from.size()==1&&to.size()==1){
        const auto pairs=slideshow::matchMorphObjects(from,to);
        const auto midpoint=slideshow::morphPose(&from[0],&to[0],.5);
        check(pairs.size()==1&&pairs[0].from==0&&pairs[0].to==0&&midpoint.bounds.x()==0&&
              midpoint.bounds.width()==300&&midpoint.rotation==45,"Morph matches and interpolates translation, scale and rotation");
        to[0].creationId="{B}";
        const auto textPairs=slideshow::matchMorphObjects(from,to);
        check(textPairs.size()==1&&textPairs[0].from==0&&textPairs[0].to==0,"Morph uniquely matches recreated text");
        to.append(to[0]);
        const auto duplicatePairs=slideshow::matchMorphObjects(from,to);
        check(duplicatePairs.size()==3,"Morph rejects ambiguous duplicate text matches");
    }
    // A copied empty rectangle can acquire a different creation ID and name.
    // An exact preset geometry and style should move instead of fading.
    const QByteArray recreatedRect(R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main"><p:cSld><p:spTree><p:sp><p:nvSpPr><p:cNvPr id="12" name="Rectangle 11"/></p:nvSpPr><p:spPr><a:xfrm><a:off x="1200" y="0"/><a:ext cx="300" cy="600"/></a:xfrm><a:prstGeom prst="rect"><a:avLst/></a:prstGeom><a:solidFill><a:schemeClr val="tx1"/></a:solidFill><a:ln><a:noFill/></a:ln></p:spPr><p:style><a:lnRef idx="2"><a:schemeClr val="accent1"/></a:lnRef></p:style></p:sp></p:spTree></p:cSld></p:sld>)XML");
    auto recreatedDest=recreatedRect;
    recreatedDest.replace("id=\"12\"","id=\"13\"").replace("Rectangle 11","Rectangle 12").replace("x=\"1200\"","x=\"700\"");
    QVector<slideshow::MorphObject> rectFrom,rectTo;
    const bool rectOk=slideshow::morphObjects(recreatedRect,&rectFrom)&&slideshow::morphObjects(recreatedDest,&rectTo);
    check(rectOk&&rectFrom.size()==1&&rectTo.size()==1&&!rectFrom[0].shapeStyleKey.isEmpty()&&
          rectFrom[0].shapeStyleKey==rectTo[0].shapeStyleKey&&
          slideshow::matchMorphObjects(rectFrom,rectTo).size()==1&&
          slideshow::morphPose(&rectFrom[0],&rectTo[0],.5).bounds.x()==950,
          "Recreated rectangle matches by identical style and moves between different IDs");
    if(rectOk&&rectFrom.size()==1&&rectTo.size()==1){
        auto ambiguous=rectTo;ambiguous.append(rectTo.first());
        check(slideshow::matchMorphObjects(rectFrom,ambiguous).size()==3,
              "Recreated shape style does not override ambiguity");
        auto changedColor=recreatedDest;changedColor.replace("val=\"tx1\"","val=\"tx2\"");
        QVector<slideshow::MorphObject> changedRect;
        check(slideshow::morphObjects(changedColor,&changedRect)&&
              slideshow::matchMorphObjects(rectFrom,changedRect).size()==2,
              "Different fill does not falsely match recreated shape");
    }
    // Re-encoded image with tiny dimension change: identical visual
    // content should move, not fade out/in. Ambiguous copies must not pair.
    slideshow::MorphObject imageA,imageB;
    imageA.kind=imageB.kind="pic";imageA.creationId="{X}";imageB.creationId="{Y}";
    imageA.mediaKey="hash-a";imageB.mediaKey="hash-b";
    QImage sample(64,64,QImage::Format_RGBA8888_Premultiplied);sample.fill(QColor(80,120,180,255));
    imageA.mediaPreview={QSize(1268,2472),sample};
    imageB.mediaPreview={QSize(1269,2473),sample};
    auto nearPairs=slideshow::matchMorphObjects({imageA},{imageB});
    check(nearPairs.size()==1&&nearPairs[0].from==0&&nearPairs[0].to==0,
          "Morph matches visually identical re-encoded picture with different ID and pixel size");
    check(slideshow::matchMorphObjects({imageA},{imageB,imageB}).size()==3,
          "Morph rejects ambiguous visually similar picture candidates");
    imageB.mediaPreview.thumbnail.fill(Qt::black);
    check(slideshow::matchMorphObjects({imageA},{imageB}).size()==2,
          "Morph does not match unrelated image content");
    imageA.originalMediaKey=imageB.originalMediaKey="shared-jpeg-xr";
    check(slideshow::matchMorphObjects({imageA},{imageB}).size()==1,
          "Morph keeps shared original photo matched when corrected raster differs");
    check(slideshow::matchMorphObjects({imageA},{imageB,imageB}).size()==3,
          "Morph original photo matching rejects ambiguous duplicate copies");
    imageA.originalMediaKey.clear();imageB.originalMediaKey.clear();
    QImage cutoutA(64,64,QImage::Format_RGBA8888_Premultiplied),cutoutB(64,64,QImage::Format_RGBA8888_Premultiplied);
    cutoutA.fill(Qt::transparent);cutoutB.fill(Qt::transparent);
    for(int y=8;y<56;++y)for(int x=12;x<52;++x){
        cutoutA.setPixelColor(x,y,QColor(80,100,120));
        cutoutB.setPixelColor(x,y,QColor(88,108,128));
    }
    imageA.mediaPreview.thumbnail=cutoutA;imageB.mediaPreview.thumbnail=cutoutB;
    check(slideshow::matchMorphObjects({imageA},{imageB}).size()==1,
          "Morph matches small brightness correction on unique transparent cutout");
    QVector<slideshow::MorphObject> scratchObjects;
    slideshow::MorphScratch scratch;
    const bool scratchOk=slideshow::morphObjects(morphSource,&scratchObjects)&&
        slideshow::morphScratchSlide(morphSource,scratchObjects,QSizeF(1000,600),&scratch);
    check(scratchOk&&scratch.centered.size()==1&&scratch.shapeIds==QVector<unsigned>{2}&&
          scratch.initiallyVisible==QVector<bool>{true}&&scratch.canvasEmu.height()>=780,
          "Morph scratch assigns stable isolated target and enlarged canvas");
    if(scratchOk){
        QVector<slideshow::MorphObject> centered;
        check(slideshow::morphObjects(scratch.slideXml,&centered)&&centered.size()==1&&
              centered[0].bounds==scratch.centered[0]&&centered[0].rotation==0&&
              centered[0].text=="Title"&&centered[0].creationId=="{A}",
              "Morph scratch moves and unrotates only top-level transform, retains text and identity");
        QByteArray resized;
        const QByteArray pres(R"(<p:presentation xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main"><p:sldSz cx="1000" cy="600"/></p:presentation>)");
        check(slideshow::morphScratchPresentation(pres,scratch.canvasEmu,&resized)&&resized.contains("cx=\"1300\"")&&resized.contains("cy=\"780\""),
              "Morph scratch enlarges only the temporary presentation canvas");
    }
    // Real decks often place a very tall picture off-slide. Isolate it
    // separately so small text retains the original page-scale resolution.
    QByteArray largeAndSmall=morphSource;
    largeAndSmall.replace("</p:spTree>",R"XML(<p:pic><p:nvPicPr><p:cNvPr id="3" name="Oversized"/></p:nvPicPr><p:spPr><a:xfrm><a:off x="200" y="650"/><a:ext cx="800" cy="1800"/></a:xfrm></p:spPr></p:pic></p:spTree>)XML");
    QVector<slideshow::MorphObject> mixedObjects;slideshow::MorphScratch smallBatch,largeBatch;
    bool mixedOk=slideshow::morphObjects(largeAndSmall,&mixedObjects)&&
        slideshow::morphScratchSlide(largeAndSmall,mixedObjects,QSizeF(1000,600),&smallBatch,QSet<unsigned>{2})&&
        slideshow::morphScratchSlide(largeAndSmall,mixedObjects,QSizeF(1000,600),&largeBatch,QSet<unsigned>{3});
    check(mixedOk&&smallBatch.shapeIds==QVector<unsigned>{2}&&largeBatch.shapeIds==QVector<unsigned>{3}&&
          smallBatch.canvasEmu.height()==780&&largeBatch.canvasEmu.height()==2340&&
          !smallBatch.slideXml.contains("Oversized")&&!largeBatch.slideXml.contains("Title"),
          "Morph isolates oversized art from smaller text without changing original object scale");
    // The scratch copy must not reroute independently centered connectors.
    const QByteArray connected(R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main"><p:cSld><p:spTree><p:cxnSp><p:nvCxnSpPr><p:cNvPr id="8" name="Elbow"/><p:cNvCxnSpPr><a:stCxn id="2" idx="2"/><a:endCxn id="3" idx="0"/></p:cNvCxnSpPr><p:nvPr/></p:nvCxnSpPr><p:spPr><a:xfrm><a:off x="40" y="50"/><a:ext cx="80" cy="200"/></a:xfrm><a:prstGeom prst="bentConnector3"><a:avLst><a:gd name="adj1" fmla="val 45000"/></a:avLst></a:prstGeom></p:spPr></p:cxnSp></p:spTree></p:cSld></p:sld>)XML");
    QVector<slideshow::MorphObject> connectorObjects;slideshow::MorphScratch connectorScratch;
    check(slideshow::morphObjects(connected,&connectorObjects)&&
          slideshow::morphScratchSlide(connected,connectorObjects,QSizeF(1000,600),&connectorScratch)&&
          !connectorScratch.slideXml.contains("stCxn")&&!connectorScratch.slideXml.contains("endCxn")&&
          connectorScratch.slideXml.contains("bentConnector3")&&connectorScratch.slideXml.contains("val 45000"),
          "Morph scratch detaches external endpoints but preserves connector routing geometry");
    // Keep only the requested presentation-order slide in a scratch package.
    const QByteArray manySlides(R"XML(<p:presentation xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships"><p:sldIdLst><p:sldId id="9" r:id="rId3"/><p:sldId id="12" r:id="rId7"/><p:sldId id="11" r:id="rId2"/></p:sldIdLst><p:sldSz cx="1000" cy="600"/></p:presentation>)XML");
    QByteArray singleSlide;
    check(slideshow::morphScratchPresentation(manySlides,QSizeF(1500,800),&singleSlide,1)&&
          singleSlide.contains("rId7")&&!singleSlide.contains("rId3")&&!singleSlide.contains("rId2")&&
          singleSlide.contains("cx=\"1500\"")&&singleSlide.contains("cy=\"800\""),
          "Morph scratch imports only the selected presentation-order slide");
    check(!slideshow::morphScratchPresentation(manySlides,QSizeF(1500,800),&singleSlide,3),
          "Morph scratch refuses an invalid slide index");
    // A real pixel test, not merely a check of the geometry data model.
    slideshow::MorphScene sceneA,sceneB;
    sceneA.pageEmu=sceneB.pageEmu=QSizeF(100,60);
    sceneA.background=QImage(100,60,QImage::Format_ARGB32_Premultiplied);
    sceneA.background.fill(Qt::white);sceneB.background=sceneA.background;
    slideshow::MorphObject moving;
    moving.kind="pic";moving.creationId="{M}";moving.bounds=QRectF(-20,20,20,20);
    sceneA.objects.append(moving);
    moving.bounds.moveLeft(60);sceneB.objects.append(moving);
    QImage sprite(20,20,QImage::Format_ARGB32_Premultiplied);sprite.fill(Qt::red);
    sceneA.sprites.append({sprite,QRectF(0,0,1,1)});sceneB.sprites=sceneA.sprites;
    sceneA.visible.append(true);sceneB.visible.append(true);
    const auto movingPairs=slideshow::matchMorphObjects(sceneA.objects,sceneB.objects);
    QImage blue(20,20,QImage::Format_ARGB32_Premultiplied);blue.fill(Qt::blue);
    const auto textures=slideshow::prepareMorphTexturePair({sprite,QRectF(0,0,1,1)},{blue,QRectF(0,0,1,1)},false,false,false,false);
    const auto blend=slideshow::blendMorphTextures(textures,.5);
    const QColor blendedPixel=blend.valid()?blend.image.pixelColor(10,10):QColor();
    check(textures.valid()&&blendedPixel.alpha()>=254&&qAbs(blendedPixel.red()-128)<=2&&qAbs(blendedPixel.blue()-128)<=2&&blendedPixel.green()==0,
          "Morph changed opaque textures remain opaque at midpoint, no background bleed");
    QImage empty(20,20,QImage::Format_ARGB32_Premultiplied);empty.fill(Qt::transparent);
    const auto transparency=slideshow::blendMorphTextures(slideshow::prepareMorphTexturePair({sprite,QRectF(0,0,1,1)},
        {empty,QRectF(0,0,1,1)},false,false,false,false),.5);
    check(transparency.valid()&&qAbs(transparency.image.pixelColor(10,10).alpha()-128)<=2,
          "Morph changed transparent textures interpolate alpha once");
    // Packed blend must match the scalar rounding even for partially
    // transparent colors and all 257 fixed-point weights.
    QImage channelA(32,1,QImage::Format_ARGB32_Premultiplied),channelB=channelA.copy();
    for(int x=0;x<32;++x){
        const int alphaA=(x*47+13)%256,alphaB=(x*91+251)%256;
        channelA.setPixel(x,0,qRgba(alphaA/2,alphaA/3,alphaA,alphaA));
        channelB.setPixel(x,0,qRgba(alphaB,alphaB/2,alphaB/4,alphaB));
    }
    const slideshow::MorphTexturePair channelPair{{channelA,QRectF(0,0,1,1)},{channelB,QRectF(0,0,1,1)}};
    bool exactBlend=true;
    for(int weight=0;weight<=256&&exactBlend;++weight){
        const auto result=slideshow::blendMorphTextures(channelPair,weight/256.0);
        if(!result.valid()){exactBlend=false;break;}
        for(int x=0;x<32;++x){
            const QRgb a=channelA.pixel(x,0),b=channelB.pixel(x,0);
            auto mix=[&](int u,int v){return (u*(256-weight)+v*weight+128)>>8;};
            if(result.image.pixel(x,0)!=qRgba(mix(qRed(a),qRed(b)),mix(qGreen(a),qGreen(b)),
                    mix(qBlue(a),qBlue(b)),mix(qAlpha(a),qAlpha(b)))){exactBlend=false;break;}
        }
    }
    check(exactBlend,"Morph packed premultiplied blend matches scalar rounding at every weight");
    // Ten different large textures formerly exceeded the global blend cap.
    // The exact original textures must remain available at both endpoints.
    {
        slideshow::MorphScene heavyA,heavyB;
        heavyA.pageEmu=heavyB.pageEmu=QSizeF(100,60);
        heavyA.background=sceneA.background;heavyB.background=sceneB.background;
        QImage largeA(1024,1024,QImage::Format_ARGB32_Premultiplied),largeB(1024,1024,QImage::Format_ARGB32_Premultiplied);
        largeA.fill(Qt::red);largeB.fill(Qt::blue);
        QVector<slideshow::MorphPair> mapping;
        for(int i=0;i<10;++i){
            slideshow::MorphObject o;o.shapeId=unsigned(i+1);o.kind="pic";o.bounds=QRectF(i*10,20,10,20);
            heavyA.objects.append(o);heavyB.objects.append(o);
            heavyA.sprites.append({largeA,QRectF(0,0,1,1)});heavyB.sprites.append({largeB,QRectF(0,0,1,1)});
            heavyA.visible.append(true);heavyB.visible.append(true);mapping.append({i,i});
        }
        const auto plan=slideshow::prepareMorphPaint(heavyA,heavyB,mapping);
        qint64 pixels=0;
        for(const auto& pair:plan.changedTextures)pixels+=qint64(pair.source.image.width())*pair.source.image.height();
        check(plan.valid&&plan.changedTextures.size()==10&&pixels<=4LL*1024*1024&&
              heavyA.sprites.first().image.size()==QSize(1024,1024),
              "Large Morph keeps all moving pairs under intermediate texture budget");
        QImage frame(100,60,QImage::Format_ARGB32_Premultiplied);frame.fill(Qt::white);
        QPainter painter(&frame);
        const bool painted=slideshow::paintMorph(painter,QRectF(0,0,100,60),heavyA,heavyB,plan,.5);
        painter.end();
        check(painted&&frame.pixelColor(5,30)==QColor(128,0,128),
              "Budgeted Morph still blends moving objects instead of dropping the transition");
        // Nine unchanged objects must not consume any intermediate blend
        // allowance, even if their original images are large.
        for(int i=1;i<10;++i)heavyB.sprites[i]=heavyA.sprites[i];
        const auto mixedPlan=slideshow::prepareMorphPaint(heavyA,heavyB,mapping);
        const auto changed=mixedPlan.changedTextures.constFind(0);
        check(mixedPlan.valid&&mixedPlan.sameSpriteDestinations.size()==9&&
              mixedPlan.changedTextures.size()==1&&changed!=mixedPlan.changedTextures.cend()&&
              changed.value().source.image.size()==QSize(1024,1024),
              "Unchanged Morph objects do not reduce the resolution of changed textures");
    }
    // A fully off-screen sprite need not blend, but its padded or rotated
    // extent can enter the visible area before the geometry rectangle does.
    {
        const QSizeF page(100,60);const QRectF viewport(0,0,100,60),local(0,0,1,1);
        const slideshow::MorphPose outside{QRectF(-50,10,20,20),0,1};
        const slideshow::MorphPose inside{QRectF(10,10,20,20),0,1};
        const slideshow::MorphPose rotated{QRectF(-25,20,20,60),90,1};
        check(!slideshow::morphSpriteOnPage(local,outside,page,viewport)&&
              slideshow::morphSpriteOnPage(local,inside,page,viewport)&&
              slideshow::morphSpriteOnPage(QRectF(0,0,3,1),outside,page,viewport)&&
              slideshow::morphSpriteOnPage(local,rotated,page,viewport),
              "Morph excludes off-screen textures without clipping rotated objects or overflow");
    }
    // Transparent destination backgrounds must fade continuously to white,
    // without retaining source pixels or allocating a new backing per frame.
    {
        auto bgA=sceneA,bgB=sceneB;
        bgA.background.fill(Qt::blue);
        bgB.background.fill(Qt::transparent);
        const auto plan=slideshow::prepareMorphPaint(bgA,bgB,movingPairs);
        auto pixelAt=[&](qreal progress){
            QImage frame(100,60,QImage::Format_ARGB32_Premultiplied);
            frame.fill(Qt::black);
            QPainter painter(&frame);
            const bool ok=slideshow::paintMorph(painter,QRectF(0,0,100,60),bgA,bgB,plan,progress);
            painter.end();
            return ok?frame.pixelColor(5,5):QColor();
        };
        const auto mid=pixelAt(.5);
        check(plan.valid&&!plan.opaqueDestinationBackground.isNull()&&
              pixelAt(0)==QColor(Qt::blue)&&pixelAt(1)==QColor(Qt::white)&&
              mid.alpha()==255&&qAbs(mid.red()-128)<=2&&qAbs(mid.green()-128)<=2&&mid.blue()==255,
              "Morph transparent destination background fades continuously to white");
    }
    const auto prepared=slideshow::prepareMorphPaint(sceneA,sceneB,movingPairs);
    const auto independent=slideshow::composeMorphScene(sceneB,false);
    check(!independent.isNull()&&independent.pixelColor(70,30)==QColor(Qt::red)&&
          slideshow::morphFrameMatches(independent,independent),
          "Morph native reference comparison accepts identical endpoints");
    QImage different=independent;different.fill(Qt::black);
    check(!slideshow::morphFrameMatches(independent,different)&&!slideshow::morphFrameMatches(independent,QImage()),
          "Morph native reference comparison rejects missing or different frame");
    check(prepared.valid&&prepared.sameBackground&&prepared.sameSpriteDestinations.contains(0),
          "Morph texture comparison and layer order prepared once");
    auto invalidPairs=movingPairs;invalidPairs.append(movingPairs.first());
    check(!slideshow::prepareMorphPaint(sceneA,sceneB,invalidPairs).valid,
          "Morph paint plan rejects duplicate mapping");
    const auto exactPage=slideshow::nativePageEmu(QByteArray(R"(<p:presentation xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main"><p:sldSz cx="12192000" cy="6858000"/></p:presentation>)"));
    check(exactPage==QSizeF(12192000,6858000),"PPTX Morph uses exact original EMU dimensions");
    check(!slideshow::nativePageEmu(QByteArray(R"(<p:presentation xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main"><p:sldSz cx="-1" cy="6858000"/></p:presentation>)")).isValid(),
          "PPTX native geometry rejects invalid size");
    auto morphFrame=[&](qreal progress){
        QImage image(100,60,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::black);
        QPainter painter(&image);
        const bool ok=slideshow::paintMorph(painter,QRectF(0,0,100,60),sceneA,sceneB,prepared,progress);
        painter.end();
        return ok?image:QImage();
    };
    const auto initialMorph=morphFrame(0),middleMorph=morphFrame(.5),finalMorph=morphFrame(1);
    check(!initialMorph.isNull()&&!middleMorph.isNull()&&!finalMorph.isNull()&&
          initialMorph.pixelColor(30,30)==QColor(Qt::white)&&
          middleMorph.pixelColor(30,30)==QColor(Qt::red)&&
          finalMorph.pixelColor(30,30)==QColor(Qt::white)&&
          finalMorph.pixelColor(70,30)==QColor(Qt::red),
          "Morph renders off-slide object moving through intermediate pixels, not full-slide Fade");
    sceneB.visible[0]=false;
    const auto hiddenEnd=morphFrame(1);
    check(!hiddenEnd.isNull()&&hiddenEnd.pixelColor(70,30)==QColor(Qt::white),
          "Morph respects destination initial animation visibility");
    // Minimal synthetic OOXML reproducing the timing-reference shape used by
    // PowerPoint. No original user content is included in the public repo.
    const QByteArray nativeAuto(R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main">
<p:timing><p:tnLst><p:par><p:cTn id="1" dur="indefinite" nodeType="tmRoot"><p:childTnLst><p:seq><p:cTn id="2" nodeType="mainSeq" dur="indefinite"><p:childTnLst>
<p:par><p:cTn id="3" fill="hold"><p:stCondLst><p:cond delay="indefinite"/><p:cond evt="onBegin" delay="0"><p:tn val="2"/></p:cond></p:stCondLst><p:childTnLst>
<p:par><p:cTn id="4" fill="hold"><p:stCondLst><p:cond delay="0"/></p:stCondLst><p:childTnLst>
<p:par><p:cTn id="5" presetID="10" presetClass="entr" nodeType="withEffect"><p:stCondLst><p:cond delay="500"/></p:stCondLst><p:childTnLst>
<p:set><p:cBhvr><p:cTn id="6" dur="1" fill="hold"><p:stCondLst><p:cond delay="0"/></p:stCondLst></p:cTn><p:tgtEl><p:spTgt spid="22"/></p:tgtEl><p:attrNameLst><p:attrName>style.visibility</p:attrName></p:attrNameLst></p:cBhvr><p:to><p:strVal val="visible"/></p:to></p:set>
<p:animEffect transition="in" filter="fade"><p:cBhvr><p:cTn id="7" dur="1000"/><p:tgtEl><p:spTgt spid="22"/></p:tgtEl></p:cBhvr></p:animEffect>
</p:childTnLst></p:cTn></p:par></p:childTnLst></p:cTn></p:par></p:childTnLst></p:cTn></p:par></p:childTnLst></p:cTn></p:seq></p:childTnLst></p:cTn></p:par></p:tnLst></p:timing></p:sld>)XML");
    QVector<slideshow::PptxEntrance> nativePlans;
    check(slideshow::pptxAutomaticEntrances(nativeAuto,&nativePlans)&&nativePlans.size()==1&&
          nativePlans[0].shapeId==22&&nativePlans[0].delayMs==500&&nativePlans[0].plan.durationMs==1000&&
          nativePlans[0].plan.kind==slideshow::TransitionKind::Fade,
          "PPTX automatic entrance resolves explicit main sequence onBegin reference and delay");
    QByteArray retimed;
    auto expectedRetimed=nativeAuto;expectedRetimed.replace("delay=\"500\"","delay=\"750\"").replace("dur=\"1000\"","dur=\"1800\"");
    check(patchNativeAutomaticTiming(nativeAuto,22,500,1000,750,1800,&retimed).ok&&retimed==expectedRetimed,
          "Native retiming changes only verified numeric timing attributes");
    check(!patchNativeAutomaticTiming(nativeAuto,22,0,1000,750,1800,&retimed).ok&&retimed==expectedRetimed,
          "Native retiming rejects stale timing without altering output");
    check(!patchNativeAutomaticTiming(nativeAuto,22,500,1000,750,99,&retimed).ok&&retimed==expectedRetimed,
          "Native retiming rejects unsupported duration");
    auto grow=nativeAuto;grow.replace("presetID=\"10\"","presetID=\"31\"");
    QByteArray channels;
    auto channel=[&](int id,const QByteArray& name,const QByteArray& first,const QByteArray& last){
        channels+="<p:anim calcmode=\"lin\" valueType=\"num\"><p:cBhvr><p:cTn id=\""+QByteArray::number(id)+"\" dur=\"1000\"/><p:tgtEl><p:spTgt spid=\"22\"/></p:tgtEl><p:attrNameLst><p:attrName>"+name+"</p:attrName></p:attrNameLst></p:cBhvr><p:tavLst><p:tav tm=\"0\"><p:val>"+first+"</p:val></p:tav><p:tav tm=\"100000\"><p:val>"+last+"</p:val></p:tav></p:tavLst></p:anim>";
    };
    channel(8,"ppt_w","<p:fltVal val=\"0\"/>","<p:strVal val=\"#ppt_w\"/>");
    channel(9,"ppt_h","<p:fltVal val=\"0\"/>","<p:strVal val=\"#ppt_h\"/>");
    channel(10,"style.rotation","<p:fltVal val=\"90\"/>","<p:fltVal val=\"0\"/>");
    grow.replace("</p:animEffect>","</p:animEffect>"+channels);
    auto expectedGrow=grow;expectedGrow.replace("dur=\"1000\"","dur=\"1400\"");
    check(patchNativeAutomaticTiming(grow,22,500,1000,500,1400,&retimed).ok&&retimed==expectedGrow,
          "Native retiming preserves all turn-and-grow channels and retimes them together");
    auto duplicateNativeTiming=grow;duplicateNativeTiming.replace("id=\"8\"","id=\"7\"");
    check(!patchNativeAutomaticTiming(duplicateNativeTiming,22,500,1000,500,1400,&retimed).ok&&retimed==expectedGrow,
          "Native retiming rejects duplicate timing node identities");
    const auto effectStart=nativeAuto.indexOf("<p:par><p:cTn id=\"5\"");
    const QByteArray effectEnd="</p:childTnLst></p:cTn></p:par>";
    const auto effectClose=nativeAuto.indexOf(effectEnd,effectStart);
    QByteArray batchAuto=nativeAuto;
    if(effectStart>=0&&effectClose>effectStart){
        const auto length=effectClose+effectEnd.size()-effectStart;
        QByteArray second=nativeAuto.mid(effectStart,length);
        second.replace("id=\"5\"","id=\"15\"").replace("id=\"6\"","id=\"16\"").replace("id=\"7\"","id=\"17\"")
            .replace("spid=\"22\"","spid=\"33\"").replace("delay=\"500\"","delay=\"600\"");
        batchAuto.insert(effectStart+length,second);
    }
    QByteArray batchOutput;
    const QList<NativeTimingEdit> batchEdits{{22,500,1000,700,1200},{33,600,1000,900,1600}};
    QVector<slideshow::PptxEntrance> batchPlans;
    check(patchNativeAutomaticTimingBatch(batchAuto,batchEdits,&batchOutput).ok&&
          slideshow::pptxAutomaticEntrances(batchOutput,&batchPlans)&&batchPlans.size()==2&&
          batchPlans[0].delayMs==700&&batchPlans[0].plan.durationMs==1200&&
          batchPlans[1].delayMs==900&&batchPlans[1].plan.durationMs==1600,
          "Native batch retimes two entrances without replacing their timing tree");
    const auto batchPrior=batchOutput;
    auto invalidBatch=batchEdits;invalidBatch[1].expectedDelay=0;
    check(!patchNativeAutomaticTimingBatch(batchAuto,invalidBatch,&batchOutput).ok&&batchOutput==batchPrior,
          "Native batch rejects stale second edit atomically");
    check(!patchNativeAutomaticTimingBatch(batchAuto,{batchEdits[0],batchEdits[0]},&batchOutput).ok&&batchOutput==batchPrior,
          "Native batch rejects duplicate targets atomically");
    const auto automaticInventory=pptpane::inspectAutomaticXml(nativeAuto);
    check(automaticInventory.available&&automaticInventory.effects.size()==1&&
          automaticInventory.effects[0].trigger=="SlideStart"&&automaticInventory.effects[0].targetNumber==22&&
          automaticInventory.effects[0].startMs==500&&automaticInventory.effects[0].endMs==1500&&
          automaticInventory.effects[0].preset=="native-fade","Native timeline shows exact automatic entrance and delay");
    auto wrongReference=nativeAuto;wrongReference.replace("<p:tn val=\"2\"/>","<p:tn val=\"3\"/>");
    check(!slideshow::pptxAutomaticEntrances(wrongReference,&nativePlans)&&nativePlans.isEmpty(),
          "PPTX automatic entrance rejects unrelated timing node reference");
    check(!pptpane::inspectAutomaticXml(wrongReference).available,"Native timeline rejects unsupported trigger");
    QString target;
    const auto entrance=QJsonDocument::fromJson(R"({"nodeName":"Seq","children":[{"nodeName":"Par","nodeType":"OnClick","children":[{"nodeName":"Set","attributeName":"Visibility","to":"visible","targetElement":"shape1"}]}]})").object();
    check(slideshow::findSimpleEntrance(entrance,&target)&&target=="shape1","native single on-click visibility entrance plan");
    const auto unsupported=QJsonDocument::fromJson(R"({"nodeName":"Seq","children":[{"nodeName":"Par","nodeType":"OnClick","children":[{"nodeName":"Animate","attributeName":"Opacity","to":"1","targetElement":"shape1"}]}]})").object();
    check(!slideshow::findSimpleEntrance(unsupported,&target),"complex animation not misrepresented as appear");
    const QSize wide=slideshow::thumbnailSize(16000,9000);
    const QSize tall=slideshow::thumbnailSize(100,100000);
    check(wide.width()==128 && wide.height()==72,"thumbnail preserves landscape aspect");
    check(tall.width()>=1 && tall.height()<=96,"portrait thumbnail bitmap bounded");
    check(!slideshow::thumbnailSize(0,100).isValid(),"reject invalid thumbnail dimensions");
    const QVector<bool> visible{false,true,false,true,false};
    check(slideshow::nativeSlideHidden(QByteArray(R"(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" show="0"/>)"))&&
          slideshow::nativeSlideHidden(QByteArray(R"(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" show="false"/>)"))&&
          !slideshow::nativeSlideHidden(QByteArray(R"(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" show="1"/>)"))&&
          !slideshow::nativeSlideHidden(QByteArray(R"(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main"><p:cSld/></p:sld>)")),
          "Native OOXML reads slide visibility without the legacy engine");
    check(slideshow::firstVisible(visible,0)==1,"show skips initial hidden slide");
    check(slideshow::firstVisible(visible,4)==3,"show from hidden last slide falls back");
    check(slideshow::firstVisible({false,false},0)==-1,"all hidden slides never shown");
    check(slideshow::jumpTo(visible,"4")==3,"number then Enter jumps to visible slide");
    check(slideshow::adjacentVisible(visible,1,1)==3&&slideshow::adjacentVisible(visible,3,-1)==1,"next and previous skip hidden slides");
    check(slideshow::adjacentVisible(visible,3,1)==-1&&slideshow::adjacentVisible(visible,1,-1)==-1,"navigation stops at visible ends");
    check(slideshow::adjacentVisible(visible,-1,1)==-1&&slideshow::adjacentVisible(visible,5,-1)==-1&&slideshow::adjacentVisible(visible,1,0)==-1,"reject invalid navigation inputs");
    check(slideshow::jumpTo(visible,"3")==-1 && slideshow::jumpTo(visible,"0")==-1 &&
          slideshow::jumpTo(visible,"6")==-1 && slideshow::jumpTo(visible,"999999999999")==-1,
          "numeric jump rejects hidden or invalid slides");
    slideshow::PlaybackHold clockHold;
    clockHold.hold(200);clockHold.hold(300);
    check(clockHold.elapsed(1000)==200,"Blank screen freezes effect clock and repeated hold is idempotent");
    clockHold.resume(1000);clockHold.resume(1100);
    check(clockHold.elapsed(1200)==400,"Resume does not consume blank-screen duration");
    clockHold.hold(1300);clockHold.resume(1500);
    check(clockHold.elapsed(1600)==600,"Multiple blank intervals accumulate without drift");
    clockHold.reset();
    check(clockHold.elapsed(25)==25,"New effect clears previous holds");
    using slideshow::nativePlaybackAdvanceDelay;
    check(nativePlaybackAdvanceDelay(5000,-1,false,false,true,false)==5000&&
          nativePlaybackAdvanceDelay(5000,-1,false,true,false,false)==5000&&
          nativePlaybackAdvanceDelay(5000,-1,false,false,false,false)==0,
          "Native timed playback advances effects and stops at the last slide");
    check(nativePlaybackAdvanceDelay(0,0,true,false,true,false)==1&&
          nativePlaybackAdvanceDelay(0,5000,true,true,true,false)==0&&
          nativePlaybackAdvanceDelay(0,5000,false,false,true,false)==0&&
          nativePlaybackAdvanceDelay(5000,0,true,false,true,true)==0,
          "Native authored advance respects pending effects, preview and pause");
    check(slideshow::autoAdvanceDelay(visible,1,5000,false,false,false,true)==5000,"autoplay advances to next visible slide");
    check(slideshow::autoAdvanceDelay(visible,3,5000,false,false,false,true)==0,"autoplay stops at last visible slide");
    check(slideshow::autoAdvanceDelay(visible,3,1000,false,false,false,true,true)==1000,
          "autoplay finishes pending entrance on last slide");
    check(slideshow::autoAdvanceDelay(visible,3,1000,true,false,false,true,true)==0&&
          slideshow::autoAdvanceDelay(visible,3,1000,false,true,false,true,true)==0&&
          slideshow::autoAdvanceDelay(visible,-1,1000,false,false,false,true,true)==0,
          "pending effects never bypass pause, blank or invalid slide");
    check(slideshow::autoAdvanceDelay(visible,1,5000,true,false,false,true)==0 &&
          slideshow::autoAdvanceDelay(visible,1,5000,false,true,false,true)==0 &&
          slideshow::autoAdvanceDelay(visible,1,5000,false,false,true,true)==0 &&
          slideshow::autoAdvanceDelay(visible,1,5000,false,false,false,false)==0,"autoplay pauses on blank, numeric entry, manual pause and render failure");
    check(slideshow::autoAdvanceDelay(visible,1,0,false,false,false,true)==0 &&
          slideshow::autoAdvanceDelay(visible,1,600001,false,false,false,true)==0,"autoplay interval bounded and manual mode unchanged");
    const QByteArray xml = "<p:sld xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\"><p:cSld/><p:clrMapOvr/><p:timing/><p:extLst/></p:sld>";
    QByteArray out;
    Options o; o.autoAdvanceMs = 3000;
    auto result = patchXml(xml, o, &out);
    check(result.ok && out.contains("advTm=\"3000\"") && out.contains("<p:fade/>") && out.indexOf("<p:transition") < out.indexOf("<p:timing"), "insert transition before timing");
    QByteArray replaced; o.effect = Effect::PushLeft;
    check(patchXml(out, o, &replaced).ok && replaced.count("<p:transition") == 1 && replaced.contains("<p:push dir=\"l\"/>") && !replaced.contains("<p:fade/>"), "replace simple transition");
    for(const auto& item:QList<QPair<Effect,QByteArray>>{
            {Effect::PushRight,"<p:push dir=\"r\"/>"},{Effect::PushUp,"<p:push dir=\"u\"/>"},
            {Effect::PushDown,"<p:push dir=\"d\"/>"},{Effect::WipeRight,"<p:wipe dir=\"r\"/>"},
            {Effect::WipeUp,"<p:wipe dir=\"u\"/>"},{Effect::WipeDown,"<p:wipe dir=\"d\"/>"}}){
        Options direction;direction.effect=item.first;QByteArray patched,clean;
        check(patchXml(xml,direction,&patched).ok&&patched.contains(item.second),"directional slide transition");
        direction.effect=Effect::None;
        check(patchXml(patched,direction,&clean).ok&&clean==xml,"directional transition removable without other changes");
    }
    o.effect = Effect::None; o.autoAdvanceMs = 0;
    QByteArray removed;
    check(patchXml(replaced, o, &removed).ok && removed == xml, "remove transition preserves original XML");
    o.onClick = false;
    check(!patchXml(xml, o, &out).ok, "reject no advance method");
    o.onClick = true;
    check(!patchXml("<not-slide/>", o, &out).ok, "reject bad XML");
    {
        const QByteArray original=R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main"><p:cSld><p:spTree><p:sp><p:nvSpPr><p:cNvPr id="42" name="Title"/></p:nvSpPr><p:txBody><a:p><a:r><a:rPr b="1"/><a:t>A &amp; B</a:t></a:r><a:r><a:t>Other</a:t></a:r><a:fld id="field"><a:t>Field</a:t></a:fld></a:p></p:txBody></p:sp></p:spTree></p:cSld><p:transition><p:fade/></p:transition><p:timing/></p:sld>)XML";
        QList<NativeTextRun> runs;QByteArray patched;
        check(nativeTextRuns(original,&runs).ok&&runs.size()==2&&runs[0].shapeId==42&&runs[0].text=="A & B",
              "List native editable runs without field text");
        if(runs.size()==2){
            QByteArray expected=original;expected.replace("A &amp; B","Trần Quốc Tuấn &lt; &amp; &gt;");
            check(patchNativeTextRun(original,0,runs[0],QString::fromUtf8("Trần Quốc Tuấn < & >"),&patched).ok&&patched==expected,
                  "Native text edit changes only selected text bytes and preserves format, timing and IDs");
            check(!patchNativeTextRun(patched,0,runs[0],"stale",&patched).ok&&
                  !patchNativeTextRun(original,1,runs[1],"new\nline",&patched).ok,
                  "Reject stale selection and multiline text edit");
        }
    }
    {
        const QByteArray xml=R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main"><p:cSld><p:spTree><p:sp><p:nvSpPr><p:cNvPr id="7" name="Text"/></p:nvSpPr><p:txBody><a:p><a:r><a:rPr sz="1200" b="1"><a:latin typeface="Arial"/></a:rPr><a:t>Alpha</a:t></a:r><a:r><a:rPr i="1"/><a:t>Beta</a:t></a:r></a:p></p:txBody></p:sp></p:spTree></p:cSld><p:timing/></p:sld>)XML";
        QList<NativeTextRun> runs;QList<NativeTextStyle> styles;QByteArray patched;
        check(nativeTextRuns(xml,&runs).ok&&nativeTextStyles(xml,&styles).ok&&runs.size()==2&&styles.size()==2,
              "Read native run typography");
        if(runs.size()==2&&styles.size()==2){
            auto expected=xml;expected.replace("sz=\"1200\" b=\"1\"","sz=\"2400\" b=\"0\" i=\"1\"");
            check(patchNativeTextStyle(xml,0,runs[0],{2400,0,1},&patched).ok&&patched==expected,
                  "Native typography preserves font family, text and timing bytes");
            check(patchNativeTextStyle(xml,1,runs[1],{1800,1,-1},&patched).ok&&
                  patched.contains("<a:rPr i=\"1\" sz=\"1800\" b=\"1\"/>"),"Native typography edits self-closing run properties");
            const auto previous=patched;
            check(!patchNativeTextStyle(xml,0,runs[1],{2400,0,1},&patched).ok&&patched==previous,
                  "Reject stale run without output mutation");
        }
    }
    {
        const QByteArray original=R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main"><p:cSld><p:spTree><p:pic><p:nvPicPr><p:cNvPr id="9" name="!!Photo"/></p:nvPicPr><p:spPr><a:xfrm rot="60000"><a:off x="-100" y="200"/><a:ext cx="300" cy="400"/></a:xfrm></p:spPr></p:pic><p:sp><p:nvSpPr><p:cNvPr id="10" name="Other"/></p:nvSpPr><p:spPr><a:xfrm><a:off x="500" y="600"/><a:ext cx="700" cy="800"/></a:xfrm></p:spPr></p:sp></p:spTree></p:cSld><p:transition/><p:timing/></p:sld>)XML";
        QList<NativeGeometry> objects;QByteArray patched;
        const QList<NativeGeometry> choices{{1,"A","pic",6350,12700,19050,25400},{2,"B","sp",63500,127000,190500,254000}};
        check(suggestNativeGeometry(choices,10,20,30,40)==0&&suggestNativeGeometry(choices,100,200,300,400)==1&&
              suggestNativeGeometry(choices,50,50,30,40)==-1&&
              suggestNativeGeometry({choices[0],choices[0]},10,20,30,40)==-1,
              "Suggest unique exact graphic selection only, reject ambiguous and unmatched coordinates");
        check(nativeGeometry(original,&objects).ok&&objects.size()==2&&objects[0].shapeId==9&&objects[0].x==-100,
              "Native position editor reads off-slide image coordinates");
        if(objects.size()==2){
            auto changed=objects[0];changed.x=-900;changed.w=1234;
            QByteArray expected=original;expected.replace("x=\"-100\"","x=\"-900\"");expected.replace("cx=\"300\"","cx=\"1234\"");
            check(patchNativeGeometry(original,objects[0],changed,&patched).ok&&patched==expected,
                  "Geometry edit changes only selected numeric attributes; preserves rotation, names and timing");
            check(!patchNativeGeometry(patched,objects[0],changed,&patched).ok,"Reject stale geometry target");
            changed.w=0;check(!patchNativeGeometry(original,objects[0],changed,&patched).ok,"Reject zero geometry");
            auto rotated=objects[0];rotated.rotation=2700000;
            auto expectedRot=original;expectedRot.replace("rot=\"60000\"","rot=\"2700000\"");
            check(objects[0].rotation==60000&&patchNativeGeometry(original,objects[0],rotated,&patched).ok&&patched==expectedRot,
                  "Native rotate changes only existing rot value");
            auto rotateNew=objects[1];rotateNew.rotation=-900000;
            auto expectedNew=original;expectedNew.replace("<a:xfrm><a:off x=\"500\"","<a:xfrm rot=\"-900000\"><a:off x=\"500\"");
            check(patchNativeGeometry(original,objects[1],rotateNew,&patched).ok&&patched==expectedNew,
                  "Native rotate inserts missing rot attribute without affecting other object");
            auto first=objects[0];first.x=700;
            auto second=objects[1];second.y=900;
            QByteArray batchExpected=original;batchExpected.replace("x=\"-100\"","x=\"700\"");batchExpected.replace("y=\"600\"","y=\"900\"");
            QList<NativeGeometryEdit> batch{{objects[0],first},{objects[1],second}};
            check(patchNativeGeometryBatch(original,batch,&patched).ok&&patched==batchExpected,
                  "Batch geometry preserves names, order, rotation and timing");
            auto stale=batch;stale[1].expected.y++;
            check(!patchNativeGeometryBatch(original,stale,&patched).ok&&patched==batchExpected,
                  "Batch geometry rejects stale target atomically");
            check(!patchNativeGeometryBatch(original,{batch[0],batch[0]},&patched).ok&&patched==batchExpected,
                  "Batch geometry rejects duplicate IDs atomically");
            QList<NativeGeometryEdit> aligned;
            check(planNativeAlignment(choices,NativeAlignment::Left,&aligned).ok&&aligned.size()==1&&
                  aligned[0].replacement.x==choices[0].x&&aligned[0].replacement.y==choices[1].y,
                  "Native alignment moves only horizontal coordinates");
            check(planNativeAlignment(choices,NativeAlignment::Bottom,&aligned).ok&&aligned.size()==1&&
                  aligned[0].replacement.y+aligned[0].replacement.h==choices[1].y+choices[1].h,
                  "Native bottom alignment preserves sizes");
            check(!planNativeAlignment(objects,NativeAlignment::Left,&aligned).ok,"Reject rotated alignment");
            QList<NativeLayer> layers;
            check(nativeLayers(original,&layers).ok&&layers.size()==2&&layers[0].shapeId==9&&layers[1].shapeId==10,
                  "Native layer order lists exact top-level IDs");
            QByteArray reordered;
            check(patchNativeLayerOrder(original,9,10,1,&reordered).ok&&
                  nativeLayers(reordered,&layers).ok&&layers[0].shapeId==10&&layers[1].shapeId==9&&
                  reordered.contains("<p:transition/><p:timing/>"),"Move native layer forward without timing change");
            QByteArray restored;
            check(patchNativeLayerOrder(reordered,9,10,-1,&restored).ok&&restored==original,
                  "Reverse native layer move restores exact bytes");
            check(!patchNativeLayerOrder(original,9,99,1,&restored).ok&&restored==original,
                  "Reject stale adjacent layer without output mutation");
            rotateNew.rotation=21600001;
            check(!patchNativeGeometry(original,objects[1],rotateNew,&patched).ok,"Reject invalid rotation");
        }
    }
    {
        const QByteArray grouped=R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main"><p:cSld><p:spTree><p:grpSp><p:nvGrpSpPr><p:cNvPr id="9" name="!!Group"/></p:nvGrpSpPr><p:grpSpPr><a:xfrm rot="60000"><a:off x="-100" y="200"/><a:ext cx="300" cy="400"/><a:chOff x="10" y="20"/><a:chExt cx="30" cy="40"/></a:xfrm></p:grpSpPr><p:grpSp><p:nvGrpSpPr><p:cNvPr id="10" name="Inner"/></p:nvGrpSpPr><p:sp><p:nvSpPr><p:cNvPr id="11" name="Child"/></p:nvSpPr><p:spPr><a:xfrm><a:off x="10" y="20"/><a:ext cx="30" cy="40"/></a:xfrm></p:spPr><p:txBody><a:p><a:r><a:rPr b="1"/><a:t>Child text</a:t></a:r></a:p></p:txBody></p:sp></p:grpSp></p:grpSp></p:spTree></p:cSld><p:timing/></p:sld>)XML";
        QList<NativeGeometry> groups;QList<NativeTextRun> words;QByteArray changed;
        check(nativeGeometry(grouped,&groups).ok&&groups.size()==1&&groups[0].shapeId==9&&groups[0].kind=="grpSp",
              "Native geometry lists outer group, not local children");
        if(groups.size()==1){
            auto moved=groups[0];moved.w=600;
            auto expected=grouped;expected.replace("cx=\"300\"","cx=\"600\"");
            check(patchNativeGeometry(grouped,groups[0],moved,&changed).ok&&changed==expected,
                  "Whole-group resize retains child transforms, rotation and timing bytes");
        }
        check(nativeTextRuns(grouped,&words).ok&&words.size()==1&&words[0].shapeId==11&&words[0].text=="Child text",
              "Native text editor resolves nested group text by child ID");
        if(words.size()==1){
            auto expected=grouped;expected.replace("Child text","Changed child");
            check(patchNativeTextRun(grouped,0,words[0],"Changed child",&changed).ok&&changed==expected,
                  "Group text edit retains all other XML bytes");
        }
        auto bad=grouped;bad.replace("cx=\"30\" cy=\"40\"/></a:xfrm></p:grpSpPr>","cx=\"0\" cy=\"40\"/></a:xfrm></p:grpSpPr>");
        check(nativeGeometry(bad,&groups).ok&&groups.isEmpty(),"Reject group with invalid child coordinate system");
    }
    {
        const QByteArray original=R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main"><p:cSld><p:spTree><p:sp><p:nvSpPr><p:cNvPr id="1" name="Box" descr="name='not a name'"/></p:nvSpPr><p:spPr><a:xfrm><a:off x="0" y="0"/><a:ext cx="100" cy="200"/></a:xfrm></p:spPr></p:sp><p:sp><p:nvSpPr><p:cNvPr id="2" name="!!Existing"/></p:nvSpPr><p:spPr><a:xfrm><a:off x="500" y="0"/><a:ext cx="100" cy="200"/></a:xfrm></p:spPr></p:sp></p:spTree></p:cSld><p:timing/></p:sld>)XML";
        QList<NativeGeometry> pairObjects;QByteArray named;
        check(nativeGeometry(original,&pairObjects).ok&&pairObjects.size()==2,"Read explicit Morph pair targets");
        if(pairObjects.size()==2){
            auto expected=original;expected.replace("name=\"Box\"","name=\"!!Pair &amp; A\"");
            check(patchMorphObjectName(original,pairObjects[0],"!!Pair & A",&named).ok&&named==expected,
                  "Explicit Morph pairing only renames selected cNvPr, preserves timing and IDs");
            check(!patchMorphObjectName(original,pairObjects[0],"!!Existing",&named).ok&&
                  !patchMorphObjectName(original,pairObjects[1],"!!Other",&named).ok,
                  "Reject duplicate or conflicting explicit Morph pairing");
        }
    }
    {
        NativeGeometry g{7,"Shape","sp",6350,12700,63500,127000},changed;
        check(nativeCanvasTransform(g,10,-5,10,0,&changed)&&changed.x==3175&&changed.y==19050&&changed.w==g.w,
              "Canvas move uses exact twips to EMU, keeps size");
        check(nativeCanvasTransform(g,1,10,20,0,&changed)&&changed.x==12700&&changed.y==25400&&changed.w==57150&&changed.h==114300,
              "Canvas upper-left resize retains opposite anchor");
        check(nativeCanvasTransform(g,9,0,0,2700000,&changed)&&changed.rotation==2700000&&changed.x==g.x,
              "Canvas rotate preserves geometry and uses OOXML angle");
        check(!nativeCanvasTransform(g,1,100,0,0,&changed),"Reject crossing canvas resize handles");
        auto fractional=g;fractional.w+=300;fractional.h-=300;
        check(nativeInspectorResize(fractional,150,250,&changed)&&changed.w==95250&&changed.h==158750&&
              changed.x==fractional.x&&changed.y==fractional.y&&changed.shapeId==fractional.shapeId,
              "Inspector resize uses exact requested absolute size without accumulating engine rounding");
        check(!nativeInspectorResize(fractional,0,250,&changed)&&changed.w==95250,
              "Inspector resize rejects invalid dimensions without altering output");
        fractional.rotation=60000;
        check(!nativeInspectorResize(fractional,150,250,&changed)&&changed.w==95250,
              "Inspector resize rejects rotated bounding boxes");
        g.rotation=5400000; // 90 degrees
        check(nativeCanvasTransform(g,10,1,1,0,&changed)&&changed.rotation==g.rotation&&changed.x==g.x+635,
              "Translate rotated object without altering its original transform size or rotation");
        check(nativeCanvasTransform(g,9,0,0,2700000,&changed)&&changed.rotation==8100000,
              "Rotate already rotated object by relative gesture");
        check(!nativeCanvasTransform(g,8,1,1,0,&changed),"Reject rotated canvas resize without local transform");
        // Original (10,20,100,200) twips rotated around its centre becomes
        // (-40,70,200,100). Both representations identify the same object.
        check(suggestNativeGeometry({g},-40,70,200,100,true)==0&&
              suggestNativeGeometry({g},10,20,100,200,true)==0&&
              suggestNativeGeometry({g},-40,70,200,100)==-1,
              "Rotated canvas bounds match only when rotation-aware operation is allowed");
        NativeGeometry overlap{8,"Overlap","pic",-25400,44450,127000,63500};
        check(suggestNativeGeometry({g,overlap},-40,70,200,100,true)==-1&&
              suggestNativeGeometry({g,overlap},-40,70,200,100,false)==-1,
              "Reject ambiguous rotated and unrotated overlapping objects");
    }
    {
        const QByteArray xml=R"XML(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main"><p:cSld><p:spTree><p:sp><p:nvSpPr><p:cNvPr id="7" name="Title"/></p:nvSpPr><p:txBody><a:p><a:r><a:rPr b="1"/><a:t>One</a:t></a:r><a:r><a:rPr i="1"/><a:t>Two</a:t></a:r></a:p></p:txBody></p:sp></p:spTree></p:cSld><p:timing/></p:sld>)XML";
        QList<NativeTextRun> runs;QByteArray output;
        check(nativeTextRuns(xml,&runs).ok&&runs.size()==2,"Read multiple formatted text runs");
        if(runs.size()==2){
            QList<NativeTextEdit> edits{{0,runs[0],QStringLiteral("A & B")},{1,runs[1],QStringLiteral("C")}};
            auto expected=xml;expected.replace(">One<",">A &amp; B<");expected.replace(">Two<",">C<");
            check(patchNativeTextBatch(xml,edits,&output).ok&&output==expected,"Atomic multi-run text edit preserves formatting and timing");
            edits.append(edits.first());
            check(!patchNativeTextBatch(xml,edits,&output).ok&&output==expected,"Reject duplicate batch targets without changing output");
        }
    }
    const QByteArray animXml = "<p:sld xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\"><p:cSld><p:spTree><p:sp><p:nvSpPr><p:cNvPr id=\"42\" name=\"Box\"/></p:nvSpPr></p:sp></p:spTree></p:cSld><p:transition/><p:extLst/></p:sld>";
    {
        const QByteArray blank="<p:sld xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\"><p:cSld><p:spTree><p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/></p:nvGrpSpPr><p:grpSpPr/></p:spTree></p:cSld></p:sld>";
        pptdiagram::Options diagram;diagram.title="Ý tưởng & <kết quả>";diagram.items={"Một","Hai","Ba","Bốn"};
        for(int l=0;l<6;++l)for(int palette=0;palette<3;++palette){
            diagram.layout=static_cast<pptdiagram::Layout>(l);diagram.palette=palette;
            QList<pptdiagram::Node> nodes;QByteArray output;
            check(pptdiagram::plan(diagram,&nodes)&&patchDiagramXml(blank,12192000,6858000,diagram,&output).ok&&
                  output.count("<p:sp ")==nodes.size()&&output.contains("&amp;")&&output.contains("&lt;")&&
                  !patchDiagramXml(output,12192000,6858000,diagram,&out).ok,
                  "editable diagram shapes, escaping and refusal to overwrite");
            const auto edges=pptdiagram::edges(diagram,nodes);
            const int expectedEdges=l==0?3:l==1?7:l==2?4:l==3?0:l==4?3:4;
            check(edges.size()==expectedEdges&&output.count("<p:cxnSp ")==expectedEdges&&
                  output.count("<a:stCxn ")==expectedEdges&&output.count("<a:endCxn ")==expectedEdges,"attached diagram connectors");
            for(const auto& edge:edges)check(edge.from!=edge.to&&edge.from>=0&&edge.to>=0&&
                edge.from<nodes.size()&&edge.to<nodes.size()&&edge.start!=edge.end,"valid connector endpoints");
            for(const auto& node:nodes)check(QRectF(0,0,1,1).contains(node.rect),"diagram bounds");
        }
        check(!patchDiagramXml(animXml,12192000,6858000,diagram,&out).ok,"reject occupied slide");
        diagram.items.clear();check(!patchDiagramXml(blank,12192000,6858000,diagram,&out).ok,"reject empty diagram");
    }
    AnimationOptions anim; anim.shapeId = 42; anim.fade = true; anim.durationMs = 750; anim.delayMs = 200;
    QByteArray animated;
    check(patchAnimationXml(animXml,anim,&animated).ok && animated.contains("spid=\"42\"") && animated.contains("dur=\"750\"") &&
        animated.contains("presetID=\"10\"") && animated.indexOf("<p:timing") > animated.indexOf("<p:transition") &&
        animated.indexOf("<p:timing") < animated.indexOf("<p:extLst"), "animation targets real shape and preserves transition order");
    // Compatibility markup can wrap a transition without containing animation.
    const QByteArray wrapper = "<mc:AlternateContent xmlns:mc=\"http://schemas.openxmlformats.org/markup-compatibility/2006\" xmlns:p14=\"http://schemas.microsoft.com/office/powerpoint/2010/main\"><mc:Choice Requires=\"p14\"><p:transition p14:dur=\"750\"><p14:flash/></p:transition></mc:Choice><mc:Fallback><p:transition><p:fade/></p:transition></mc:Fallback></mc:AlternateContent>";
    QByteArray compatible=animXml;compatible.replace("<p:transition/>",wrapper);
    Options newMorph;newMorph.effect=Effect::Morph;newMorph.morphDurationMs=1800;
    QByteArray authoredMorph,retimedMorph;
    check(patchXml(animXml,newMorph,&authoredMorph).ok&&slideshow::nativeSlideTiming(authoredMorph).morphMs==1800&&
          authoredMorph.contains("<p:fade/>")&&authoredMorph.contains("<p:extLst/>"),
          "Author native Morph byObject with compatible Fade fallback");
    newMorph.morphDurationMs=2400;
    check(patchXml(authoredMorph,newMorph,&retimedMorph).ok&&slideshow::nativeSlideTiming(retimedMorph).morphMs==2400&&
          retimedMorph.count("<mc:AlternateContent")==1,
          "Edit native Morph duration without adding another transition");
    QByteArray authoredAnimated;
    check(patchAnimationXml(authoredMorph,anim,&authoredAnimated).ok&&
          patchXml(authoredAnimated,newMorph,&retimedMorph).ok&&
          retimedMorph.mid(retimedMorph.indexOf("<p:timing"))==authoredAnimated.mid(authoredAnimated.indexOf("<p:timing")),
          "Retiming Morph preserves animation timing bytes");
    check(!patchXml(compatible,newMorph,&out).ok,"Refuse replacing unrelated extended transition with Morph");
    newMorph.morphDurationMs=0;
    check(!patchXml(animXml,newMorph,&out).ok,"Reject invalid Morph duration");
    {
        auto automatic=authoredMorph;
        automatic.replace("advClick=\"1\"","advClick=\"0\" advTm=\"0\"");
        Options durationOnly;durationOnly.effect=Effect::Morph;durationOnly.morphDurationMs=1700;
        QByteArray retimed;
        check(patchXml(automatic,durationOnly,&retimed).ok&&
              slideshow::nativeSlideTiming(retimed).advanceMs==0&&
              slideshow::nativeSlideTiming(retimed).morphMs==1700&&retimed.count("advClick=\"0\"")==2,
              "Retiming existing Morph preserves immediate automatic advance and click flags");
        durationOnly.preserveMorphAdvance=false;durationOnly.autoAdvanceMs=4200;
        check(patchXml(automatic,durationOnly,&retimed).ok&&
              slideshow::nativeSlideTiming(retimed).advanceMs==4200&&retimed.count("advClick=\"1\"")==2,
              "Explicit Morph timing override replaces original automatic advance");
    }
    QByteArray compatibleAnimated, compatibleRestored;
    check(patchAnimationXml(compatible,anim,&compatibleAnimated).ok &&
          compatibleAnimated.contains(wrapper) &&
          compatibleAnimated.indexOf("<p:timing") > compatibleAnimated.indexOf("</mc:AlternateContent>") &&
          compatibleAnimated.indexOf("<p:timing") < compatibleAnimated.indexOf("<p:extLst") &&
          clearAnimationXml(compatibleAnimated,&compatibleRestored).ok && compatibleRestored==compatible,
          "animation preserves transition compatibility wrapper and clear restores exact bytes");
    QByteArray hiddenTiming=compatible;hiddenTiming.replace("<p:transition><p:fade/></p:transition>","<p:timing/>");
    check(!patchAnimationXml(hiddenTiming,anim,&out).ok,"reject hidden timing in compatibility branch");
    QByteArray mixedBranch=compatible;mixedBranch.replace("<p:fade/>","<p:timing/>");
    check(!patchAnimationXml(mixedBranch,anim,&out).ok,"reject unexpected timing inside transition");
    QByteArray unknown=animXml;unknown.replace("<p:transition/>","<x:unknown xmlns:x=\"urn:unknown\"/>");
    check(!patchAnimationXml(unknown,anim,&out).ok,"reject unknown slide-level markup");
    QList<AnimationOptions> decoded;
    const auto loaded=readAnimationSequenceXml(animated,&decoded);
    check(loaded.ok&&decoded.size()==1&&decoded.first().shapeId==42&&decoded.first().fade&&
          decoded.first().durationMs==750&&decoded.first().delayMs==200,
          "decode existing animation for editing");
    QByteArray inherited=animated;inherited.replace("<p:timing xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\">","<p:timing>");
    check(readAnimationSequenceXml(inherited,&decoded).ok&&decoded.size()==1,
          "decode timing with inherited namespace declaration");
    QByteArray unknownTiming=animated;unknownTiming.replace("presetID=\"10\"","presetID=\"99\"");
    check(!readAnimationSequenceXml(unknownTiming,&decoded).ok&&decoded.size()==1,
          "refuse unknown preset without mutating editor state");
    QByteArray changedTiming=animated;changedTiming.replace("restart=\"never\"","restart=\"always\"");
    check(!readAnimationSequenceXml(changedTiming,&decoded).ok,"refuse timing semantics not reproduced by writer");
    AnimationOptions replacement=anim;replacement.durationMs=1200;
    QByteArray replacedAnimation, expectedReplacement;
    check(replaceAnimationSequenceXml(animated,{replacement},&replacedAnimation).ok &&
          patchAnimationXml(animXml,replacement,&expectedReplacement).ok && replacedAnimation==expectedReplacement,
          "explicit replacement changes only timing and preserves slide bytes");
    QByteArray unchangedOutput="sentinel";
    check(!replaceAnimationSequenceXml(animated,{},&unchangedOutput).ok && unchangedOutput=="sentinel",
          "invalid replacement leaves output untouched");
    check(!replaceAnimationSequenceXml(animXml,{replacement},&unchangedOutput).ok && unchangedOutput=="sentinel",
          "replacement refuses slide without existing timing");
    {
    // Real OOXML producers wrap newer transitions with a fallback.
    const QByteArray compatTransition=R"(<mc:AlternateContent xmlns:mc="http://schemas.openxmlformats.org/markup-compatibility/2006" xmlns:p14="http://schemas.microsoft.com/office/powerpoint/2010/main"><mc:Choice Requires="p14"><p:transition p14:dur="500"><p14:flash/></p:transition></mc:Choice><mc:Fallback><p:transition><p:fade/></p:transition></mc:Fallback></mc:AlternateContent>)";
    QByteArray compatSlide=animXml;
    compatSlide.replace("<p:transition/>",compatTransition);
    // Locate the existing transition regardless of the fixture's concrete effect.
    if(!compatSlide.contains(compatTransition)){
        const auto start=compatSlide.indexOf("<p:transition");
        const auto end=compatSlide.indexOf("</p:transition>",start);
        if(start>=0&&end>=start)compatSlide.replace(start,end+qsizetype(sizeof("</p:transition>")-1)-start,compatTransition);
    }
    QByteArray compatAnimated,compatCleared;
    check(compatSlide.contains(compatTransition)&&patchAnimationXml(compatSlide,anim,&compatAnimated).ok&&
          compatAnimated.contains(compatTransition)&&compatAnimated.indexOf("<p:timing")>compatAnimated.indexOf("</mc:AlternateContent>")&&
          clearAnimationXml(compatAnimated,&compatCleared).ok&&compatCleared==compatSlide,
          "Animation supports compatible Transition wrapper, preserves exact original bytes");
    // Reduced from a fresh unsaved Impress 25.2.3.2 presentation export:
    // root namespace declarations, default transition, and no extLst.
    const QByteArray freshDefault=R"(<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" xmlns:mc="http://schemas.openxmlformats.org/markup-compatibility/2006" xmlns:p14="http://schemas.microsoft.com/office/powerpoint/2010/main"><p:cSld><p:spTree><p:sp><p:nvSpPr><p:cNvPr id="42" name=""/></p:nvSpPr></p:sp></p:spTree></p:cSld><mc:AlternateContent><mc:Choice Requires="p14"><p:transition spd="slow" p14:dur="2000"></p:transition></mc:Choice><mc:Fallback><p:transition spd="slow"></p:transition></mc:Fallback></mc:AlternateContent></p:sld>)";
    QByteArray freshAnimated,freshRestored;
    check(patchAnimationXml(freshDefault,anim,&freshAnimated).ok&&
          freshAnimated.indexOf("<p:timing")>freshAnimated.indexOf("</mc:AlternateContent>")&&
          freshAnimated.indexOf("<p:timing")<freshAnimated.indexOf("</p:sld>")&&
          clearAnimationXml(freshAnimated,&freshRestored).ok&&freshRestored==freshDefault,
          "regression: newly created Impress slide default transition does not block Animation");
    QByteArray hiddenTiming=compatSlide;
    hiddenTiming.replace("<p:transition><p:fade/></p:transition>","<p:timing/>");
    check(!patchAnimationXml(hiddenTiming,anim,&out).ok,"reject alternate timing rather than overwrite it");
    QByteArray unknownExtension=animXml;
    unknownExtension.replace("<p:extLst/>","<custom:unknown xmlns:custom=\"urn:unknown\"/><p:extLst/>");
    check(!patchAnimationXml(unknownExtension,anim,&out).ok,"reject unrecognized root extension");
    }
    // All eight added filter families support both entrance and exit.
    const QList<QPair<AnimationFilter,QByteArray>> extraFilters{
        {AnimationFilter::Wipe,"wipe(left)"},{AnimationFilter::Blinds,"blinds(vertical)"},
        {AnimationFilter::Circle,"circle(out)"},{AnimationFilter::Diamond,"diamond(out)"},
        {AnimationFilter::Dissolve,"dissolve"},{AnimationFilter::Wheel,"wheel(4)"},
        {AnimationFilter::Checkerboard,"checkerboard(across)"},{AnimationFilter::Split,"barn(outVertical)"}
    };
    for(const auto& pair:extraFilters)for(bool exiting:{false,true}){
        AnimationOptions extra;extra.shapeId=42;extra.durationMs=650;extra.filter=pair.first;extra.exit=exiting;
        QByteArray filtered,restored;QList<AnimationTiming> filterTiming;
        check(planAnimation({extra},&filterTiming).ok&&filterTiming.first().endMs==(exiting?651:650)&&
              patchAnimationXml(animXml,extra,&filtered).ok&&
              filtered.contains(QByteArray("filter=\"")+pair.second+"\"")&&
              filtered.contains(exiting?"transition=\"out\"":"transition=\"in\"")&&
              filtered.contains(exiting?"val=\"hidden\"":"val=\"visible\"")&&
              readAnimationSequenceXml(filtered,&decoded).ok&&decoded.size()==1&&decoded.first().filter==pair.first&&
              decoded.first().exit==exiting&&decoded.first().durationMs==650&&
              clearAnimationXml(filtered,&restored).ok&&restored==animXml,
              "extended animation filter roundtrip");
    }
    for(const auto f:{AnimationFilter::FlyLeft,AnimationFilter::FlyRight,AnimationFilter::FlyTop,AnimationFilter::FlyBottom,AnimationFilter::Zoom}){
        for(bool exit:{false,true}){
            AnimationOptions motion;motion.shapeId=42;motion.filter=f;motion.durationMs=800;motion.exit=exit;
            QByteArray result,restored;QList<AnimationTiming> times;
            const bool zoom=f==AnimationFilter::Zoom;
            check(planAnimation({motion},&times).ok&&times.first().endMs==(exit?801:800)&&
                  patchAnimationXml(animXml,motion,&result).ok&&
                  result.contains(zoom?"presetID=\"23\"":"presetID=\"2\"")&&
                  result.count("<p:anim calcmode=")==(zoom?2:1)&&result.contains("tm=\"100000\"")&&
                  result.contains("dur=\"800\"")&&readAnimationSequenceXml(result,&decoded).ok&&
                  decoded.size()==1&&decoded.first().filter==f&&decoded.first().exit==exit&&
                  clearAnimationXml(result,&restored).ok&&restored==animXml,
                  "motion and zoom animation keyframe roundtrip");
        }
    }
    // Reproduce a two-channel Fly from an authored single-axis effect.
    for(bool exiting:{false,true}){
        using namespace dung::pptmodel;
        AnimationOptions motion;motion.shapeId=42;motion.filter=AnimationFilter::FlyLeft;motion.durationMs=800;motion.exit=exiting;
        QByteArray xml;
        TimingTree timing;
        const bool parsed=patchAnimationXml(animXml,motion,&xml).ok&&readTimingTree(xml,&timing);
        auto findEffect=[](auto&& self,TimingNode& n)->TimingNode*{
            if(n.name=="cTn"&&n.attributes.contains("presetClass"))return &n;
            for(auto& child:n.children)if(auto* found=self(self,child))return found;
            return nullptr;
        };
        auto* effect=parsed?findEffect(findEffect,timing.root):nullptr;
        TimingNode* leaves=nullptr;
        if(effect)for(auto& child:effect->children)if(child.name=="childTnLst")leaves=&child;
        bool appended=false;
        if(leaves){
            for(qsizetype i=0;i<leaves->children.size();++i){
                if(leaves->children[i].name!="anim")continue;
                TimingNode vertical=leaves->children[i];
                auto convert=[](auto&& self,TimingNode& n)->void{
                    n.text.replace("ppt_x","ppt_y");
                    for(auto it=n.attributes.begin();it!=n.attributes.end();++it){
                        it.value().replace("ppt_x","ppt_y");
                        it.value().replace("0-#ppt_w/2","0-#ppt_h/2");
                        it.value().replace("1+#ppt_w/2","1+#ppt_h/2");
                    }
                    for(auto& child:n.children)self(self,child);
                };
                convert(convert,vertical);
                leaves->children.append(std::move(vertical));appended=true;break;
            }
        }
        ScheduledEffect decodedFly;
        check(appended&&decodeScheduledEffect(*effect,0,&decodedFly)&&
              decodedFly.kind==slideshow::TransitionKind::Fly&&decodedFly.dx!=0&&decodedFly.dy!=0&&
              decodedFly.durationMs==800&&decodedFly.exit==exiting,
              "Synchronized diagonal Fly entrance and exit decode both authored motion channels");
    }
    // OOXML floating point values can use decimal or scientific notation.
    for(bool exiting:{false,true}){
        using namespace dung::pptmodel;
        AnimationOptions zoom;zoom.shapeId=42;zoom.filter=AnimationFilter::Zoom;zoom.durationMs=800;zoom.exit=exiting;
        QByteArray xml;TimingTree timing;
        const bool parsed=patchAnimationXml(animXml,zoom,&xml).ok&&readTimingTree(xml,&timing);
        auto findEffect=[](auto&& self,TimingNode& n)->TimingNode*{
            if(n.name=="cTn"&&n.attributes.contains("presetClass"))return &n;
            for(auto& child:n.children)if(auto* found=self(self,child))return found;
            return nullptr;
        };
        auto* effect=parsed?findEffect(findEffect,timing.root):nullptr;
        auto rewrite=[](auto&& self,TimingNode& n,const QString& value)->int{
            int count=0;
            if((n.name=="strVal"||n.name=="fltVal")&&n.attr("val")=="0"){
                n.name="fltVal";n.attributes.insert("val",value);++count;
            }
            for(auto& child:n.children)count+=self(self,child,value);
            return count;
        };
        ScheduledEffect decodedZoom;
        const bool accepted=effect&&rewrite(rewrite,*effect,QStringLiteral("0.00e0"))==2&&
            decodeScheduledEffect(*effect,0,&decodedZoom)&&decodedZoom.kind==slideshow::TransitionKind::Zoom&&
            decodedZoom.durationMs==800&&decodedZoom.exit==exiting;
        check(accepted,"Numeric zero lexical variants decode Zoom entrance and exit");
        if(accepted){
            auto invalidate=[](auto&& self,TimingNode& n)->void{
                if(n.name=="fltVal"&&n.attr("val")=="0.00e0")n.attributes.insert("val",QStringLiteral("0.5"));
                for(auto& child:n.children)self(self,child);
            };
            invalidate(invalidate,*effect);
            check(!decodeScheduledEffect(*effect,0,&decodedZoom),"Nonzero size keyframes must not silently decode as Zoom");
        }
    }
    for(const auto filter:{AnimationFilter::FlyLeft,AnimationFilter::FlyRight,AnimationFilter::FlyTop,AnimationFilter::FlyBottom,AnimationFilter::Zoom})
        for(bool exiting:{false,true}){
            using namespace dung::pptmodel;
            AnimationOptions motion;motion.shapeId=42;motion.filter=filter;motion.durationMs=800;motion.exit=exiting;
            QByteArray xml;
            const bool authored=patchAnimationXml(animXml,motion,&xml).ok;
            auto strict=xml;
            strict.replace("tm=\"0\"","tm=\"0.0%\"");
            strict.replace("tm=\"100000\"","tm=\"100%\"");
            TimingTree tree;QVector<AnimationGroup> groups;
            const auto kind=filter==AnimationFilter::Zoom?slideshow::TransitionKind::Zoom:slideshow::TransitionKind::Fly;
            const bool compiled=authored&&strict!=xml&&readTimingTree(strict,&tree)&&compileAnimationGroups(tree,&groups);
            check(compiled&&groups.size()==1&&groups[0].effects.size()==1&&
                  groups[0].effects[0].kind==kind&&groups[0].effects[0].exit==exiting&&groups[0].effects[0].durationMs==800,
                  "Native Fly and Zoom accept strict percentage keyframe endpoints");
            for(const QByteArray& invalid:{QByteArray("99.9%"),QByteArray("101%"),QByteArray("NaN%")}){
                auto bad=strict;bad.replace("tm=\"100%\"","tm=\""+invalid+"\"");
                check(readTimingTree(bad,&tree)&&!compileAnimationGroups(tree,&groups),
                      "Nonendpoint keyframes must not be silently approximated");
            }
        }
    AnimationOptions invalidFilter;invalidFilter.shapeId=42;invalidFilter.filter=static_cast<AnimationFilter>(99);
    check(!patchAnimationXml(animXml,invalidFilter,&out).ok,"reject unknown animation filter");
    check(!patchAnimationXml(animated,anim,&out).ok,"refuse overwrite existing animation");
    QByteArray cleared;
    check(clearAnimationXml(animated,&cleared).ok&&cleared==animXml,"clear generated animation preserves exact slide bytes");
    check(!clearAnimationXml(animXml,&cleared).ok&&cleared==animXml,"no timing rejected without changing output");
    QByteArray emptyTiming=animXml;emptyTiming.replace("<p:extLst/>","<p:timing/><p:extLst/>");
    check(clearAnimationXml(emptyTiming,&cleared).ok&&cleared==animXml,"clear self-closing timing only");
    QByteArray fromEmptyTiming;
    check(patchAnimationXml(emptyTiming,anim,&fromEmptyTiming).ok&&fromEmptyTiming==animated,
          "empty timing placeholder does not block new animation");
    QByteArray unknownEmpty=emptyTiming;unknownEmpty.replace("<p:timing/>","<p:timing><p:extLst/></p:timing>");
    check(!patchAnimationXml(unknownEmpty,anim,&out).ok,"preserve nonempty unknown timing");
    {
    QByteArray filledEmpty,emptyRestored;
    check(patchAnimationXml(emptyTiming,anim,&filledEmpty).ok&&clearAnimationXml(filledEmpty,&emptyRestored).ok&&emptyRestored==animXml,"add Animation to an empty engine timing container");
    QByteArray emptyLists=emptyTiming;emptyLists.replace("<p:timing/>","<p:timing><p:tnLst/><p:bldLst/></p:timing>");
    check(patchAnimationXml(emptyLists,anim,&filledEmpty).ok&&clearAnimationXml(filledEmpty,&emptyRestored).ok&&emptyRestored==animXml,"add Animation to empty timing lists");
    }
    QByteArray duplicateTiming=emptyTiming;duplicateTiming.replace("<p:extLst/>","<p:timing/><p:extLst/>");
    check(!clearAnimationXml(duplicateTiming,&cleared).ok,"reject duplicate timing");
    QByteArray complexTiming=animXml;complexTiming.replace("<p:extLst/>","<p:timing><p:tnLst><!-- keep parsing --><p:par/></p:tnLst></p:timing><p:extLst/>");
    check(clearAnimationXml(complexTiming,&cleared).ok&&cleared==animXml,"clear nested timing while retaining extLst and transition");
    anim.shapeId=43;
    check(!patchAnimationXml(animXml,anim,&out).ok,"reject missing shape");
    const QByteArray masterXml="<p:sldMaster xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\"><p:cSld><p:bg><p:bgRef idx=\"1001\"/></p:bg><p:spTree/></p:cSld><p:clrMap/></p:sldMaster>";
    QByteArray masterOut;
    check(patchMasterBackground(masterXml,QStringLiteral("123abc"),&masterOut).ok && masterOut.contains("val=\"123ABC\"") && !masterOut.contains("bgRef") && masterOut.contains("<p:spTree/>"),"change actual master background, retain shape tree");
    check(!patchMasterBackground(masterXml,QStringLiteral("bad"),&out).ok,"reject invalid RGB");
    QByteArray twoShapes = animXml;
    twoShapes.replace("</p:spTree>", "<p:pic><p:nvPicPr><p:cNvPr id=\"43\" name=\"Picture\"/></p:nvPicPr></p:pic></p:spTree>");
    // Graphic frames (tables/charts) are animated as a whole, not individual cells or series.
    QByteArray frameXml=animXml;
    frameXml.replace("</p:spTree>","<p:graphicFrame><p:nvGraphicFramePr><p:cNvPr id=\"45\" name=\"Table\"/></p:nvGraphicFramePr></p:graphicFrame></p:spTree>");
    AnimationOptions frame; frame.shapeId=45; frame.fade=true;
    QByteArray frameAnimated;
    check(patchAnimationXml(frameXml,frame,&frameAnimated).ok &&
          frameAnimated.contains("spid=\"45\"") &&
          frameAnimated.contains("<p:graphicFrame>"),"animate a top-level graphic frame as a single target");
    QByteArray frameCleared;
    check(clearAnimationXml(frameAnimated,&frameCleared).ok&&frameCleared==frameXml,
          "clearing graphic frame timing preserves the original frame exactly");
    QByteArray groupFrame=animXml;
    groupFrame.replace("</p:spTree>","<p:grpSp><p:graphicFrame><p:nvGraphicFramePr><p:cNvPr id=\"45\" name=\"Nested\"/></p:nvGraphicFramePr></p:graphicFrame></p:grpSp></p:spTree>");
    check(!patchAnimationXml(groupFrame,frame,&out).ok,"reject nested graphic frame until grouped targets are supported");
    QByteArray groupXml=animXml;
    groupXml.replace("</p:spTree>","<p:grpSp><p:nvGrpSpPr><p:cNvPr id=\"46\" name=\"Group\"/></p:nvGrpSpPr><p:grpSpPr/><p:sp><p:nvSpPr><p:cNvPr id=\"47\" name=\"Child\"/></p:nvSpPr></p:sp><p:grpSp><p:nvGrpSpPr><p:cNvPr id=\"48\" name=\"Nested\"/></p:nvGrpSpPr><p:grpSpPr/></p:grpSp></p:grpSp></p:spTree>");
    AnimationOptions group; group.shapeId=46; group.fade=true;
    QByteArray groupAnimated;
    check(patchAnimationXml(groupXml,group,&groupAnimated).ok &&
          groupAnimated.contains("spid=\"46\"") && !groupAnimated.contains("spid=\"47\"") &&
          !groupAnimated.contains("spid=\"48\""),"animate entire top-level group without targeting descendants");
    QByteArray groupCleared;
    check(clearAnimationXml(groupAnimated,&groupCleared).ok && groupCleared==groupXml,
          "clear group animation preserves original group and children");
    group.shapeId=47;
    check(!patchAnimationXml(groupXml,group,&out).ok,"reject individual grouped child");
    group.shapeId=48;
    check(!patchAnimationXml(groupXml,group,&out).ok,"reject nested group");
    QByteArray duplicateGroup=groupXml; duplicateGroup.replace("id=\"47\"","id=\"46\"");
    group.shapeId=46;
    check(!patchAnimationXml(duplicateGroup,group,&out).ok,"reject duplicate ID between group and child");
    QByteArray duplicateFrame=frameXml;
    duplicateFrame.replace("id=\"45\"","id=\"42\"");
    check(!patchAnimationXml(duplicateFrame,frame,&out).ok,"reject duplicate frame identifier");
    AnimationOptions first; first.shapeId=42; first.fade=true; first.durationMs=750;
    AnimationOptions second; second.shapeId=43; second.delayMs=200;
    QByteArray sequence;
    const auto multi=patchAnimationSequenceXml(twoShapes,{second,first},&sequence);
    check(multi.ok && sequence.count("nodeType=\"clickEffect\"")==2 &&
          sequence.indexOf("spid=\"43\"")<sequence.indexOf("spid=\"42\""),"two click groups preserve user order");
    QXmlStreamReader timing(sequence); QSet<QString> ids; bool unique=true;
    while(!timing.atEnd()) { timing.readNext(); if(timing.isStartElement() && timing.name()==QLatin1String("cTn")) {
        const QString id=timing.attributes().value(QStringLiteral("id")).toString(); if(id.isEmpty()||ids.contains(id)) unique=false; ids.insert(id);
    }}
    check(!timing.hasError() && unique && ids.size()==11,"all timing nodes unique, XML well formed");
    check(!patchAnimationSequenceXml(twoShapes,{first,first},&out).ok,"reject duplicate entrance target");
    check(!patchAnimationSequenceXml(sequence,{first,second},&out).ok,"reject existing timing");
    check(!patchAnimationSequenceXml(twoShapes,{},&out).ok,"reject empty sequence");
    {
        AnimationOptions longSpin;longSpin.shapeId=42;longSpin.spinDegrees=180;
        longSpin.durationMs=5000;longSpin.repeatCount=10;longSpin.autoReverse=true;
        AnimationOptions following;following.shapeId=43;following.fade=true;
        following.trigger=AnimationTrigger::AfterPrevious;following.durationMs=750;following.delayMs=250;
        QByteArray authored;QList<AnimationTiming> planned;
        dung::pptmodel::TimingTree tree;QVector<dung::pptmodel::AnimationGroup> groups;
        check(planAnimation({longSpin,following},&planned).ok&&planned.size()==2&&planned[1].startMs==100250,
              "Long repeat chain produces a valid offset beyond 30 seconds");
        check(patchAnimationSequenceXml(twoShapes,{longSpin,following},&authored).ok&&
              dung::pptmodel::readTimingTree(authored,&tree)&&
              dung::pptmodel::compileAnimationGroups(tree,&groups)&&groups.size()==1&&
              groups.first().span==101000&&groups.first().effects.size()==2&&
              std::any_of(groups.first().effects.cbegin(),groups.first().effects.cend(),[](const auto& item){
                  return item.shapeId==43&&item.startMs==100250;
              }),"Native playback accepts long click timing emitted by the writer");
    }
    {
        AnimationOptions firstSlot;firstSlot.shapeId=42;firstSlot.fade=true;firstSlot.durationMs=700;
        AnimationOptions secondSlot;secondSlot.shapeId=43;secondSlot.fade=true;secondSlot.durationMs=300;
        secondSlot.trigger=AnimationTrigger::AfterPrevious;
        QList<AnimationOptions> sequence{firstSlot,secondSlot};
        QList<AnimationTiming> plan;
        check(moveAnimationSlot(&sequence,1,-1).ok&&sequence[0].shapeId==43&&sequence[1].shapeId==42&&
              sequence[0].trigger==AnimationTrigger::Click&&sequence[1].trigger==AnimationTrigger::AfterPrevious&&
              planAnimation(sequence,&plan).ok&&plan[1].startMs==300,"Reorder preserves click and relative timing slots");
        check(!moveAnimationSlot(&sequence,0,-1).ok&&sequence[0].shapeId==43,"Reject out-of-range move without mutation");
        check(moveAnimationSlot(&sequence,0,1).ok&&sequence[0].shapeId==42&&sequence[1].shapeId==43,
              "Reorder in either direction");
        AnimationOptions leave=firstSlot;leave.exit=true;leave.trigger=AnimationTrigger::AfterPrevious;
        sequence={firstSlot,leave};
        check(!moveAnimationSlot(&sequence,1,-1).ok&&!sequence[0].exit&&sequence[1].exit,
              "Reject exit before entrance without mutation");
        AnimationOptions spin=firstSlot;spin.fade=false;spin.spinDegrees=90;spin.trigger=AnimationTrigger::WithPrevious;
        sequence={firstSlot,secondSlot,spin};
        check(moveAnimationSlot(&sequence,2,-2).ok&&sequence[0].spinDegrees==90&&
              sequence[1].shapeId==42&&sequence[2].shapeId==43&&
              sequence[0].trigger==AnimationTrigger::Click&&
              sequence[1].trigger==AnimationTrigger::AfterPrevious&&
              sequence[2].trigger==AnimationTrigger::WithPrevious,
              "Multi-row drag preserves trigger slots");
        check(moveAnimationSlot(&sequence,0,2).ok&&sequence[2].spinDegrees==90,
              "Multi-row drag to later slot");
        sequence={firstSlot,secondSlot,leave};
        check(!moveAnimationSlot(&sequence,2,-2).ok&&!sequence[0].exit&&sequence[2].exit,
              "Reject invalid multi-row drag atomically");

    }
    {
        AnimationOptions e;e.shapeId=42;e.spinDegrees=180;e.durationMs=1000;
        e.smoothStart=20;e.smoothEnd=30;e.repeatCount=2;e.autoReverse=true;
        QByteArray authored,recreated;QList<AnimationOptions> loaded;
        dung::pptmodel::TimingTree tree;QVector<dung::pptmodel::AnimationGroup> schedule;
        check(patchAnimationSequenceXml(twoShapes,{e},&authored).ok&&
              readAnimationSequenceXml(authored,&loaded).ok&&loaded.size()==1&&
              loaded.first().smoothStart==20&&loaded.first().smoothEnd==30&&
              patchAnimationSequenceXml(twoShapes,loaded,&recreated).ok&&recreated==authored,
              "Smooth start/end exact OOXML roundtrip");
        check(dung::pptmodel::readTimingTree(authored,&tree)&&
              dung::pptmodel::compileAnimationGroups(tree,&schedule)&&schedule.size()==1&&
              schedule.first().effects.size()==1&&schedule.first().effects.first().accel==20000&&
              schedule.first().effects.first().decel==30000&&schedule.first().span==4000,
              "Smooth start/end scheduler combined with repeat and reverse");
        // The same ramps may be serialized using percentage lexical values.
        auto percentXml=authored;
        percentXml.replace("accel=\"20000\"","accel=\"20%\"");
        percentXml.replace("decel=\"30000\"","decel=\"30.0%\"");
        const bool percentCompiled=percentXml!=authored&&
            dung::pptmodel::readTimingTree(percentXml,&tree)&&
            dung::pptmodel::compileAnimationGroups(tree,&schedule);
        check(percentCompiled&&schedule.size()==1&&schedule[0].effects.size()==1&&
              schedule[0].effects[0].accel==20000&&schedule[0].effects[0].decel==30000,
              "Native percentage ramp values preserve smooth start and end");
        for(const QByteArray& invalid:{QByteArray("-1%"),QByteArray("100.1%"),QByteArray("80%"),QByteArray("NaN%")}){
            auto bad=percentXml;bad.replace("accel=\"20%\"","accel=\""+invalid+"\"");
            check(dung::pptmodel::readTimingTree(bad,&tree)&&
                  !dung::pptmodel::compileAnimationGroups(tree,&schedule),
                  "Reject out of range or conflicting percentage ramps");
        }
        {
            using namespace dung::pptmodel;
            TimingTree timing;
            const bool parsed=readTimingTree(authored,&timing);
            auto findEffect=[](auto&& self,TimingNode& n)->TimingNode*{
                if(n.name=="cTn"&&n.attributes.contains("presetClass"))return &n;
                for(auto& child:n.children)if(auto* found=self(self,child))return found;
                return nullptr;
            };
            auto* node=parsed?findEffect(findEffect,timing.root):nullptr;
            bool removed=false;
            if(node){
                node->attributes.insert("fill",QStringLiteral("freeze"));
                for(auto& list:node->children)if(list.name=="childTnLst")
                    for(auto& leaf:list.children)for(auto& common:leaf.children)if(common.name=="cBhvr")
                        for(auto& child:common.children)if(child.name=="cTn"){
                            child.attributes.remove("fill");removed=true;
                        }
            }
            ScheduledEffect result;
            check(removed&&decodeScheduledEffect(*node,0,&result)&&result.hold,
                  "Emphasis inherits freeze when the behavior has no explicit fill");
        }
        dung::pptmodel::ScheduledEffect ease;ease.durationMs=1000;ease.accel=20000;ease.decel=30000;
        using dung::pptmodel::emphasisProgress;
        check(emphasisProgress(ease,0)==0&&emphasisProgress(ease,1000)==1,"Easing endpoints");
        check(qAbs(emphasisProgress(ease,100)-1./30)<0.00001&&
              qAbs(emphasisProgress(ease,500)-8./15)<0.00001&&
              qAbs(emphasisProgress(ease,850)-0.95)<0.00001,"Trapezoidal velocity integral");
        bool monotone=true;
        for(int ms=1;ms<=1000;++ms)if(emphasisProgress(ease,ms)<emphasisProgress(ease,ms-1))monotone=false;
        check(monotone,"Easing never moves backward on forward leg");
        ease.durationMs=2000;ease.autoReverse=true;
        check(qAbs(emphasisProgress(ease,300)-emphasisProgress(ease,1700))<0.00001,
              "Reversed easing retraces forward leg");
        e.smoothStart=80;e.smoothEnd=30;
        check(!patchAnimationSequenceXml(twoShapes,{e},&out).ok,"Reject overlapping easing ramps");
    }
    {
        AnimationOptions e;e.shapeId=42;e.durationMs=500;e.spinDegrees=90;e.repeatCount=3;
        AnimationOptions next;next.shapeId=43;next.trigger=AnimationTrigger::AfterPrevious;
        for(bool reverse:{false,true})for(bool hold:{false,true}){
            e.autoReverse=reverse;e.holdFinal=hold;
            QByteArray authored,recreated;QList<AnimationOptions> loaded;QList<AnimationTiming> plan;
            dung::pptmodel::TimingTree tree;QVector<dung::pptmodel::AnimationGroup> schedule;
            const int span=reverse?3000:1500;
            check(planAnimation({e,next},&plan).ok&&plan.size()==2&&plan[1].startMs==span&&
                  patchAnimationSequenceXml(twoShapes,{e,next},&authored).ok&&
                  readAnimationSequenceXml(authored,&loaded).ok&&loaded.size()==2&&
                  loaded[0].repeatCount==3&&loaded[0].autoReverse==reverse&&loaded[0].holdFinal==hold&&
                  patchAnimationSequenceXml(twoShapes,loaded,&recreated).ok&&authored==recreated,
                  "Repeated emphasis timing round trip");
            check(dung::pptmodel::readTimingTree(authored,&tree)&&
                  dung::pptmodel::compileAnimationGroups(tree,&schedule)&&schedule.size()==1&&
                  std::any_of(schedule[0].effects.cbegin(),schedule[0].effects.cend(),[&](const auto& item){
                      return item.shapeId==42&&item.durationMs==span&&item.repeatCount==3;
                  }),"Native repeat schedule matches authoring");
        }
        dung::pptmodel::ScheduledEffect effect;effect.durationMs=1500;effect.repeatCount=3;
        check(dung::pptmodel::emphasisProgress(effect,250)==0.5&&
              dung::pptmodel::emphasisProgress(effect,500)==0&&
              dung::pptmodel::emphasisProgress(effect,1500)==1,"Repeat cycle boundaries");
        effect.autoReverse=true;effect.durationMs=3000;
        check(dung::pptmodel::emphasisProgress(effect,500)==1&&
              dung::pptmodel::emphasisProgress(effect,750)==0.5&&
              dung::pptmodel::emphasisProgress(effect,3000)==0,"Auto reverse repeated cycles");
        effect.autoReverse=false;effect.hold=false;
        check(dung::pptmodel::emphasisProgress(effect,3000)==0,"Repeat remove final pose");
        // Native files can contain fractional repeat counts even though
        // the editing UI currently exposes whole repeats only.
        for(int kind=0;kind<3;++kind)for(bool reverse:{false,true})for(bool hold:{false,true}){
            AnimationOptions partial;partial.shapeId=42;partial.durationMs=800;
            partial.repeatCount=2;partial.autoReverse=reverse;partial.holdFinal=hold;
            if(kind==0)partial.spinDegrees=90;
            else if(kind==1)partial.scalePercent=150;
            else partial.motionPath=QStringLiteral("M 0 0 L 0.2 0 E");
            QByteArray xml;
            const bool authored=patchAnimationSequenceXml(twoShapes,{partial},&xml).ok;
            for(const QByteArray& count:{QByteArray("500"),QByteArray("1250"),QByteArray("20000")}){
                auto candidate=xml;
                candidate.replace("repeatCount=\"2000\"","repeatCount=\""+count+"\"");
                dung::pptmodel::TimingTree tree;
                QVector<dung::pptmodel::AnimationGroup> groups;
                const int cycle=reverse?1600:800;
                const int span=cycle*count.toInt()/1000;
                const bool compiled=authored&&candidate!=xml&&dung::pptmodel::readTimingTree(candidate,&tree)&&
                    dung::pptmodel::compileAnimationGroups(tree,&groups)&&groups.size()==1&&
                    groups[0].effects.size()==1;
                check(compiled,"Fractional repeat native effect compiles");
                if(!compiled)continue;
                const auto& item=groups[0].effects[0];
                const qreal phase=count=="500"?0.5:count=="1250"?0.25:1.;
                const qreal expected=hold?(reverse?1-qAbs(2*phase-1):phase):0.;
                check(item.cycleMs==cycle&&item.durationMs==span&&groups[0].span==span&&
                      qAbs(dung::pptmodel::emphasisProgress(item,span)-expected)<0.00001&&
                      qAbs(dung::pptmodel::emphasisProgress(item,span+50)-expected)<0.00001,
                      "Fractional repeat preserves final pose and total schedule length");
            }
        }
        for(int kind=0;kind<3;++kind)for(bool reverse:{false,true})for(bool hold:{false,true}){
            AnimationOptions limited;limited.shapeId=42;limited.durationMs=800;
            limited.repeatCount=2;limited.autoReverse=reverse;limited.holdFinal=hold;
            if(kind==0)limited.spinDegrees=90;
            else if(kind==1)limited.scalePercent=150;
            else limited.motionPath=QStringLiteral("M 0 0 L 0.2 0 E");
            QByteArray xml;
            const bool authored=patchAnimationSequenceXml(twoShapes,{limited},&xml).ok;
            for(const QByteArray& limit:{QByteArray("400"),QByteArray("1800"),QByteArray("3200")}){
                auto candidate=xml;
                candidate.replace("repeatCount=\"2000\"","repeatDur=\""+limit+"\"");
                dung::pptmodel::TimingTree tree;
                QVector<dung::pptmodel::AnimationGroup> groups;
                const int cycle=reverse?1600:800,span=limit.toInt();
                const bool compiled=authored&&candidate!=xml&&dung::pptmodel::readTimingTree(candidate,&tree)&&
                    dung::pptmodel::compileAnimationGroups(tree,&groups)&&groups.size()==1&&groups[0].effects.size()==1;
                check(compiled,"Finite repeatDur native effect compiles");
                if(!compiled)continue;
                const auto& item=groups[0].effects[0];
                const qreal phase=span%cycle?qreal(span%cycle)/cycle:1.;
                const qreal expected=hold?(reverse?1-qAbs(2*phase-1):phase):0.;
                check(item.cycleMs==cycle&&item.durationMs==span&&groups[0].span==span&&
                      qAbs(dung::pptmodel::emphasisProgress(item,span)-expected)<0.00001,
                      "Explicit repeat duration preserves partial last cycle and fill");
            }
            for(const QByteArray& invalid:{QByteArray("repeatDur=\"indefinite\""),QByteArray("repeatDur=\"0\""),
                                           QByteArray("repeatDur=\"500000\""),QByteArray("repeatDur=\"800\" repeatCount=\"2000\"")}){
                auto candidate=xml;candidate.replace("repeatCount=\"2000\"",invalid);
                dung::pptmodel::TimingTree tree;QVector<dung::pptmodel::AnimationGroup> groups;
                check(authored&&candidate!=xml&&dung::pptmodel::readTimingTree(candidate,&tree)&&
                      !dung::pptmodel::compileAnimationGroups(tree,&groups),
                      "Unsupported repeatDur must not silently play incorrect timing");
            }
        }
        e.repeatCount=21;
        check(!patchAnimationSequenceXml(twoShapes,{e},&out).ok,"Reject excessive repeat count");
    }
    {
        for(int kind=0;kind<3;++kind)for(bool reverse:{false,true})for(bool hold:{false,true}){
            AnimationOptions e;e.shapeId=42;e.durationMs=800;e.autoReverse=reverse;e.holdFinal=hold;
            if(kind==0)e.spinDegrees=180;
            else if(kind==1)e.scalePercent=150;
            else e.motionPath=QStringLiteral("M 0 0 L 0.2 0 E");
            AnimationOptions next;next.shapeId=43;next.trigger=AnimationTrigger::AfterPrevious;
            QByteArray authored,recreated;QList<AnimationOptions> loaded;QList<AnimationTiming> plan;
            dung::pptmodel::TimingTree tree;QVector<dung::pptmodel::AnimationGroup> schedule;
            const int span=reverse?1600:800;
            check(planAnimation({e,next},&plan).ok&&plan.size()==2&&plan[1].startMs==span&&
                  patchAnimationSequenceXml(twoShapes,{e,next},&authored).ok&&
                  readAnimationSequenceXml(authored,&loaded).ok&&loaded.size()==2&&
                  loaded[0].autoReverse==reverse&&loaded[0].holdFinal==hold&&
                  patchAnimationSequenceXml(twoShapes,loaded,&recreated).ok&&authored==recreated,
                  "Emphasis reverse and fill timing round trip");
            check(dung::pptmodel::readTimingTree(authored,&tree)&&
                  dung::pptmodel::compileAnimationGroups(tree,&schedule)&&schedule.size()==1&&
                  schedule[0].effects.size()==2&&
                  std::any_of(schedule[0].effects.cbegin(),schedule[0].effects.cend(),[&](const auto& item){
                      return item.shapeId==42&&item.durationMs==span&&item.autoReverse==reverse&&item.hold==hold;
                  }),"Emphasis native timing matches authoring");
        }
    }
    {
        for(const bool spin:{false,true}){
            AnimationOptions emphasis;emphasis.shapeId=42;emphasis.durationMs=900;
            if(spin)emphasis.spinDegrees=-180;else emphasis.scalePercent=150;
            QByteArray authored,recreated;QList<AnimationOptions> decodedEmphasis;
            dung::pptmodel::TimingTree tree;QVector<dung::pptmodel::AnimationGroup> schedule;
            check(patchAnimationSequenceXml(twoShapes,{emphasis},&authored).ok&&
                  readAnimationSequenceXml(authored,&decodedEmphasis).ok&&decodedEmphasis.size()==1&&
                  decodedEmphasis.first().spinDegrees==emphasis.spinDegrees&&
                  decodedEmphasis.first().scalePercent==emphasis.scalePercent&&
                  patchAnimationSequenceXml(twoShapes,decodedEmphasis,&recreated).ok&&authored==recreated,
                  "Emphasis exact authoring round trip");
            check(dung::pptmodel::readTimingTree(authored,&tree)&&
                  dung::pptmodel::compileAnimationGroups(tree,&schedule)&&schedule.size()==1&&
                  schedule.first().effects.size()==1&&schedule.first().effects.first().emphasis&&
                  schedule.first().effects.first().rotationBy==(spin?-180.:0.)&&
                  schedule.first().effects.first().scaleX==(spin?1.:1.5)&&
                  schedule.first().effects.first().scaleY==(spin?1.:1.5),
                  "Authored emphasis native playback parameters");
        }
        AnimationOptions mixed;mixed.shapeId=42;mixed.spinDegrees=90;mixed.scalePercent=150;
        QByteArray invalid;
        check(!patchAnimationSequenceXml(twoShapes,{mixed},&invalid).ok,"Reject ambiguous mixed emphasis options");
    }
    {
        using K=slideshow::TransitionKind;
        const struct {AnimationFilter filter;K kind;} masks[]{
            {AnimationFilter::Blinds,K::Blinds},{AnimationFilter::Circle,K::Circle},
            {AnimationFilter::Diamond,K::Diamond},{AnimationFilter::Dissolve,K::Dissolve},
            {AnimationFilter::Wheel,K::Wheel},{AnimationFilter::Checkerboard,K::Checkerboard},
            {AnimationFilter::Split,K::Split}
        };
        for(const auto& mask:masks)for(const bool exit:{false,true}){
            AnimationOptions effect;effect.shapeId=42;effect.filter=mask.filter;effect.exit=exit;effect.durationMs=800;
            QByteArray authored;dung::pptmodel::TimingTree tree;QVector<dung::pptmodel::AnimationGroup> schedule;
            check(patchAnimationSequenceXml(twoShapes,{effect},&authored).ok&&
                  dung::pptmodel::readTimingTree(authored,&tree)&&
                  dung::pptmodel::compileAnimationGroups(tree,&schedule)&&schedule.size()==1&&
                  schedule.first().effects.size()==1&&schedule.first().effects.first().kind==mask.kind&&
                  schedule.first().effects.first().exit==exit&&schedule.first().effects.first().durationMs==800,
                  "Authored geometric entrance/exit compiles without Fade substitution");
        }
    }
    {
        AnimationOptions move;move.shapeId=42;move.durationMs=900;
        move.motionPath=QStringLiteral("M 0 0 C 0.1 -0.2 0.2 0.2 0.3 0 E");
        QByteArray authored,recreated;QList<AnimationOptions> loadedMotion;
        dung::pptmodel::TimingTree tree;QVector<dung::pptmodel::AnimationGroup> schedule;
        check(patchAnimationSequenceXml(twoShapes,{move},&authored).ok&&
              readAnimationSequenceXml(authored,&loadedMotion).ok&&loadedMotion.size()==1&&
              loadedMotion.first().motionPath==move.motionPath&&loadedMotion.first().durationMs==900&&
              patchAnimationSequenceXml(twoShapes,loadedMotion,&recreated).ok&&authored==recreated,
              "Motion Path authoring exact round trip");
        check(dung::pptmodel::readTimingTree(authored,&tree)&&
              dung::pptmodel::compileAnimationGroups(tree,&schedule)&&schedule.size()==1&&
              schedule.first().effects.size()==1&&schedule.first().effects.first().motion&&
              schedule.first().effects.first().durationMs==900,
              "Authored Motion Path compiles for native player");
        move.trigger=AnimationTrigger::AfterPrevious;
        check(patchAnimationSequenceXml(twoShapes,{first,move},&authored).ok&&
              dung::pptmodel::readTimingTree(authored,&tree)&&
              dung::pptmodel::compileAnimationGroups(tree,&schedule)&&schedule.size()==1&&
              schedule.first().effects.size()==2&&schedule.first().effects.last().startMs==750,
              "Authored entrance followed by Motion Path");
        move.trigger=AnimationTrigger::Click;move.motionPath=QStringLiteral("M 0.1 0 L 0.3 0 E");
        check(!patchAnimationSequenceXml(twoShapes,{move},&authored).ok,"Reject nonzero motion origin");
        move.motionPath=QStringLiteral("M 0 0 L 0 0 E");
        check(!patchAnimationSequenceXml(twoShapes,{move},&authored).ok,"Reject zero-length motion");
    }
    QByteArray threeShapes=twoShapes;
    threeShapes.replace("</p:spTree>","<p:sp><p:nvSpPr><p:cNvPr id=\"44\" name=\"Third\"/></p:nvSpPr></p:sp></p:spTree>");
    AnimationOptions with=second;with.trigger=AnimationTrigger::WithPrevious;with.fade=true;with.durationMs=500;with.delayMs=100;
    AnimationOptions after;after.shapeId=44;after.trigger=AnimationTrigger::AfterPrevious;after.delayMs=200;
    // Author real slide-start timing, not a slide transition or a click group.
    AnimationOptions autoFirst=first;autoFirst.trigger=AnimationTrigger::SlideStart;autoFirst.delayMs=100;
    AnimationOptions autoWipe=with;autoWipe.fade=false;autoWipe.filter=AnimationFilter::Wipe;autoWipe.delayMs=250;
    QByteArray automaticCreated,automaticRecreated;
    QList<AnimationOptions> automaticDecoded;
    QVector<slideshow::PptxEntrance> automaticNative;
    check(patchAnimationSequenceXml(twoShapes,{autoFirst,autoWipe},&automaticCreated).ok&&
          slideshow::pptxAutomaticEntrances(automaticCreated,&automaticNative)&&automaticNative.size()==2&&
          automaticNative[0].delayMs==100&&automaticNative[1].delayMs==350&&
          automaticNative[0].plan.kind==slideshow::TransitionKind::Fade&&
          automaticNative[1].plan.kind==slideshow::TransitionKind::Wipe&&
          automaticNative[1].plan.durationMs==500,"author slide-start Fade and Wipe that native playback decodes");
    check(readAnimationSequenceXml(automaticCreated,&automaticDecoded).ok&&automaticDecoded.size()==2&&
          automaticDecoded[0].trigger==AnimationTrigger::SlideStart&&automaticDecoded[1].trigger==AnimationTrigger::WithPrevious&&
          automaticDecoded[1].delayMs==250&&
          patchAnimationSequenceXml(twoShapes,automaticDecoded,&automaticRecreated).ok&&
          automaticRecreated==automaticCreated,"edit and round-trip authored automatic timing without loss");
    check(!patchAnimationSequenceXml(twoShapes,{autoFirst,second},&out).ok,
          "reject mixed click and automatic groups until supported");
    auto autoGrow=autoWipe;autoGrow.filter=AnimationFilter::TurnAndGrow;
    QByteArray growCreated,growRecreated;
    check(patchAnimationSequenceXml(twoShapes,{autoFirst,autoGrow},&growCreated).ok&&
          slideshow::pptxAutomaticEntrances(growCreated,&automaticNative)&&automaticNative.size()==2&&
          automaticNative[1].turnAndGrow&&automaticNative[1].delayMs==350&&
          automaticNative[1].plan.durationMs==500,"author native Turn and Grow with all three motion channels");
    check(readAnimationSequenceXml(growCreated,&automaticDecoded).ok&&automaticDecoded.size()==2&&
          automaticDecoded[1].filter==AnimationFilter::TurnAndGrow&&
          patchAnimationSequenceXml(twoShapes,automaticDecoded,&growRecreated).ok&&growCreated==growRecreated,
          "edit and round-trip native Turn and Grow without replacing with Fade");
    {
        using namespace dung::pptmodel;
        auto numericGrow=growCreated;
        numericGrow.replace("<p:fltVal val=\"90\"","<p:fltVal val=\"9e1\"");
        numericGrow.replace("<p:fltVal val=\"0\"","<p:fltVal val=\"0.0\"");
        numericGrow.replace("tm=\"0\"","tm=\"0%\"");
        numericGrow.replace("tm=\"100000\"","tm=\"100.0%\"");
        TimingTree timing;
        QVector<AnimationGroup> groups;
        bool found=false;
        if(readTimingTree(numericGrow,&timing)&&compileAnimationGroups(timing,&groups))
            for(const auto& group:groups)for(const auto& effect:group.effects)
                if(effect.turnAndGrow&&effect.durationMs==500)found=true;
        check(found,"Turn and Grow decodes equivalent decimal and exponent keyframes");
    }
    auto unsupportedAuto=autoWipe;unsupportedAuto.filter=AnimationFilter::Zoom;
    check(!patchAnimationSequenceXml(twoShapes,{autoFirst,unsupportedAuto},&out).ok,
          "reject unsupported automatic effect rather than replace with Fade");

    QList<AnimationTiming> plan;
    check(planAnimation({first,with,after},&plan).ok && plan.size()==3 && plan[0].click==1 &&
          plan[0].startMs==0 && plan[0].endMs==750 && plan[1].startMs==100 && plan[1].endMs==600 &&
          plan[2].startMs==800 && plan[2].endMs==801,"mixed triggers calculate previous start and finish correctly");
    QByteArray mixed;
    check(patchAnimationSequenceXml(threeShapes,{first,with,after},&mixed).ok &&
          mixed.count("nodeType=\"clickEffect\"")==1 && mixed.count("nodeType=\"withEffect\"")==1 &&
          mixed.count("nodeType=\"afterEffect\"")==1 && mixed.count("delay=\"indefinite\"")==1 &&
          mixed.contains("delay=\"800\""),"mixed triggers share a click group with correct offset");
    QByteArray regeneratedMixed;
    check(readAnimationSequenceXml(mixed,&decoded).ok&&decoded.size()==3&&
          decoded[1].trigger==AnimationTrigger::WithPrevious&&decoded[1].delayMs==100&&
          decoded[2].trigger==AnimationTrigger::AfterPrevious&&decoded[2].delayMs==200&&
          patchAnimationSequenceXml(threeShapes,decoded,&regeneratedMixed).ok&&regeneratedMixed==mixed,
          "load editable mixed trigger timeline without changing semantics");
    check(!planAnimation({with,first},&plan).ok,"first row cannot depend on absent previous animation");
    check(!patchAnimationSequenceXml(threeShapes,{after},&out).ok,"reject dependent first animation");
    // Exit presets remain distinct from entrance presets and delay the hidden state until fade finishes.
    AnimationOptions disappear; disappear.shapeId=42; disappear.exit=true; disappear.delayMs=200;
    QByteArray exitXml;
    check(patchAnimationXml(animXml,disappear,&exitXml).ok && exitXml.contains("presetClass=\"exit\"")
        && exitXml.contains("presetID=\"1\"") && exitXml.contains("val=\"hidden\"")
        && !exitXml.contains("val=\"visible\"") && !exitXml.contains("<p:animEffect"),"disappear emits hidden state only");
    AnimationOptions fadeOut=second; fadeOut.exit=true; fadeOut.fade=true; fadeOut.durationMs=750;
    fadeOut.trigger=AnimationTrigger::WithPrevious;
    check(planAnimation({disappear,fadeOut},&plan).ok && plan.size()==2 &&
        plan[1].startMs==400 && plan[1].endMs==1151,"exit timeline accounts for final visibility step");
    QByteArray exits;
    check(patchAnimationSequenceXml(twoShapes,{disappear,fadeOut},&exits).ok &&
        exits.count("presetClass=\"exit\"")==2 && exits.contains("transition=\"out\"") &&
        exits.contains("presetID=\"10\"") && exits.contains("delay=\"750\"") &&
        !exits.contains("transition=\"in\""),"fade out emits exit animation and delayed hidden state");
    QXmlStreamReader exitReader(exits);
    while(!exitReader.atEnd()) exitReader.readNext();
    check(!exitReader.hasError(),"exit timing XML is well formed");
    check(!patchAnimationSequenceXml(twoShapes,{disappear,first},&out).ok,"reject entrance after exit on same shape");
    AnimationOptions later=disappear; later.delayMs=0;
    QByteArray enterExit;
    check(patchAnimationSequenceXml(twoShapes,{first,later},&enterExit).ok &&
          enterExit.count("spid=\"42\"")==3 && enterExit.contains("presetClass=\"entr\"") &&
          enterExit.contains("presetClass=\"exit\"") && enterExit.indexOf("val=\"visible\"")<enterExit.indexOf("val=\"hidden\""),
          "one entrance and one exit on same shape in separate click groups");
    later.trigger=AnimationTrigger::AfterPrevious;
    check(planAnimation({first,later},&plan).ok && plan.size()==2 && plan[1].click==1 &&
          plan[1].startMs==plan[0].endMs,"same shape exit after entrance within one click");
    later.trigger=AnimationTrigger::WithPrevious;later.delayMs=100;
    check(!planAnimation({first,later},&plan).ok,"reject overlapping entrance and exit");
    later.delayMs=750;
    check(planAnimation({first,later},&plan).ok && plan[1].startMs==750,"allow exit at exact entrance end");
    later.trigger=AnimationTrigger::Click;
    check(!planAnimation({first,later,later},&plan).ok,"reject duplicate exit");
    QXmlStreamReader pairReader(enterExit);QSet<QString> pairIds;bool pairUnique=true;
    while(!pairReader.atEnd()){pairReader.readNext();if(pairReader.isStartElement()&&pairReader.name()==QLatin1String("cTn")){
        const auto id=pairReader.attributes().value(QStringLiteral("id")).toString();
        if(id.isEmpty()||pairIds.contains(id))pairUnique=false;pairIds.insert(id);
    }}
    check(!pairReader.hasError() && pairUnique,"paired timing XML well formed with unique IDs");
    check(!patchAnimationXml(exitXml,disappear,&out).ok,"preserve existing exit timing");
    if (argc > 1) {
        const QString src = QString::fromLocal8Bit(argv[1]);
        QFile before(src); before.open(QIODevice::ReadOnly); const auto bytes = before.readAll(); before.close();
        QTemporaryDir temp; const QString dst = temp.filePath(QStringLiteral("result.pptx"));
        QString error; const auto entries = slideEntries(src, &error);
        check(!entries.isEmpty(), "read actual PPTX slide order");
        o.effect = Effect::Fade;
        const auto expected=sourceFingerprint(src);
        // Change two entries together, while verifying every other entry's
        // compressed data metadata and uncompressed content stay unchanged.
        {
            ft::ZipReader original;QString why;
            const auto multi=temp.filePath(QStringLiteral("multi-entry.pptx"));
            const auto missing=temp.filePath(QStringLiteral("missing-entry.pptx"));
            const QString first=QStringLiteral("ppt/presentation.xml"),second=QStringLiteral("[Content_Types].xml");
            bool ok=original.open(src,&why);
            QByteArray one,two;
            const auto* p=original.find(first);const auto* ct=original.find(second);
            ok=ok&&p&&ct&&original.read(*p,&one,&why)&&original.read(*ct,&two,&why);
            if(ok){
                // XML comments are harmless and provide distinct payloads.
                one.append("<!--multi-one-->");two.append("<!--multi-two-->");
                ok=dung::word::replaceZipEntries(src,multi,{{first,one},{second,two}},&why);
                ft::ZipReader copied;
                ok=ok&&copied.open(multi,&why)&&copied.entries().size()==original.entries().size();
                if(ok)for(const auto& old:original.entries()){
                    const auto* item=copied.find(old.name);QByteArray data;
                    if(!item||!copied.read(*item,&data,&why)){ok=false;break;}
                    if(old.name==first){if(data!=one)ok=false;}
                    else if(old.name==second){if(data!=two)ok=false;}
                    else {
                        QByteArray before;
                        if(old.crc!=item->crc||old.method!=item->method||old.csize!=item->csize||
                           !original.read(old,&before,&why)||before!=data)ok=false;
                    }
                    if(!ok)break;
                }
            }
            check(ok&&sourceFingerprint(src)==expected,"one-pass ZIP replacements preserve all untouched entries and original source");
            check(!dung::word::replaceZipEntries(src,missing,{{first,one},{"not-a-real-entry",two}},&why)&&
                  !QFile::exists(missing)&&!dung::word::replaceZipEntries(src,multi,{{first,one}},&why),
                  "one-pass ZIP replacements reject missing targets and existing destination");
        }
        {
            const auto extended=temp.filePath("extended.pptx"),rejected=temp.filePath("extend-rejected.pptx");
            const QString newEntry=QStringLiteral("ppt/test-extra.xml");
            const QByteArray payload("<test>new part</test>");
            ft::ZipReader original,copy;QByteArray actual;QString why;
            bool ok=original.open(src,&why)&&dung::word::extendZipEntries(src,extended,{},{{newEntry,payload}},&why)&&
                copy.open(extended,&why)&&copy.entries().size()==original.entries().size()+1;
            if(ok){const auto* added=copy.find(newEntry);ok=added&&copy.read(*added,&actual,&why)&&actual==payload;}
            if(ok)for(const auto& old:original.entries()){
                const auto* now=copy.find(old.name);
                if(!now||now->crc!=old.crc||now->usize!=old.usize||now->csize!=old.csize||now->method!=old.method){ok=false;break;}
            }
            check(ok&&sourceFingerprint(src)==expected,"explicit ZIP addition preserves every original part");
            check(!dung::word::extendZipEntries(src,rejected,{},{{QStringLiteral("ppt/presentation.xml"),payload}},&why)&&
                  !QFile::exists(rejected)&&
                  !dung::word::extendZipEntries(src,rejected,{},{{QStringLiteral("../outside.xml"),payload}},&why)&&
                  !QFile::exists(rejected),"ZIP extension rejects existing names and traversal");
        }
        {
            QImage sample(64,32,QImage::Format_ARGB32_Premultiplied);sample.fill(Qt::red);
            QByteArray png;QBuffer buffer(&png);buffer.open(QIODevice::WriteOnly);
            const bool encoded=sample.save(&buffer,"PNG");buffer.close();
            NativeShapeOptions position;position.x=914400;position.y=914400;position.w=1828800;position.h=914400;
            const auto pictureDest=temp.filePath("native-picture.pptx");
            const auto result=createNativeInsertPictureCopy(src,pictureDest,1,position,png,expected);
            bool ok=encoded&&result.ok;
            ft::ZipReader original,copy;QByteArray beforeSlide,afterSlide;QString why;
            ok=ok&&original.open(src,&why)&&copy.open(pictureDest,&why)&&copy.entries().size()==original.entries().size()+1;
            if(ok){
                const auto* old=original.find(entries.first());const auto* now=copy.find(entries.first());
                ok=old&&now&&original.read(*old,&beforeSlide,&why)&&copy.read(*now,&afterSlide,&why);
            }
            QList<NativeGeometry> prior,after;
            if(ok)ok=nativeGeometry(beforeSlide,&prior).ok&&nativeGeometry(afterSlide,&after).ok&&after.size()==prior.size()+1;
            if(ok){
                const auto& picture=after.last();QString media;QByteArray raw;
                ok=picture.kind=="pic"&&picture.x==position.x&&picture.w==position.w&&
                    nativePictureMedia(pictureDest,1,picture.shapeId,&media).ok;
                if(ok){const auto* part=copy.find(media);ok=part&&copy.read(*part,&raw,&why)&&raw==png;}
            }
            check(ok&&sourceFingerprint(src)==expected,"Native picture package insertion roundtrips independent PNG bytes and preserves source");
            const auto invalidPicture=temp.filePath("native-picture-invalid.pptx");
            check(!createNativeInsertPictureCopy(src,invalidPicture,1,position,QByteArray("not an image"),expected).ok&&
                !QFile::exists(invalidPicture),"Native insertion rejects invalid image without publishing output");
        }
        // Exercise the replacement architecture without opening any LOK
        // document: a geometry gesture changes a single in-memory slide.
        dung::pptmodel::PresentationModel model;
        QString modelError;
        const bool modelOpened=model.open(src,&modelError);
        check(modelOpened&&model.slideCount()==entries.size()&&model.pageEmu().width()>0,
              "Native presentation model reads actual PPTX slide order and page size");
        if(modelOpened){
            dung::pptmodel::SlideScene scene;
            const bool sceneReady=dung::pptmodel::readScene(model,0,&scene,&modelError);
            check(sceneReady&&scene.pageEmu==model.pageEmu()&&!scene.nodes.isEmpty(),
                  "Native scene parses slide and objects without LOK");
            QByteArray unsafePart;
            check(!model.readPart("../outside",&unsafePart)&&
                  !model.readPart("https://example.invalid/a.png",&unsafePart),
                  "Native renderer cannot read external paths");
            QByteArray originalXml;
            QList<NativeGeometry> geometry;
            const bool geometryReady=model.slideXml(0,&originalXml,&modelError)&&
                model.geometry(0,&geometry,&modelError)&&!geometry.isEmpty();
            check(geometryReady,"Native presentation model reads shape geometry directly");
            if(geometryReady){
                auto moved=geometry.first();moved.x+=6350;
                const bool changed=model.moveOrResize(0,geometry.first(),moved,&modelError);
                QByteArray changedXml,undone,redone;
                check(changed&&model.changedPartCount()==1&&model.canUndo()&&
                      model.slideXml(0,&changedXml)&&changedXml!=originalXml&&sourceFingerprint(src)==expected,
                      "Native geometry edit modifies memory only and preserves source");
                dung::pptmodel::SlideScene movedScene;
                bool sceneMoved=dung::pptmodel::readScene(model,0,&movedScene,&modelError);
                bool foundMoved=false;
                if(sceneMoved)for(const auto& node:movedScene.nodes)
                    if(node.id==moved.shapeId&&node.hasTransform&&node.bounds.x()==moved.x)foundMoved=true;
                check(foundMoved,"Scene reads current in-memory geometry, not original package pixels");
                check(model.undo(&modelError)&&model.changedPartCount()==0&&model.canRedo()&&
                      model.slideXml(0,&undone)&&undone==originalXml,
                      "Undo restores original slide bytes without a package reload");
                check(model.redo(&modelError)&&model.changedPartCount()==1&&
                      model.slideXml(0,&redone)&&redone==changedXml,
                      "Redo restores edited slide bytes");
                const auto modelDest=temp.filePath("native-model-save.pptx");
                const bool saved=model.saveCopy(modelDest,&modelError);
                ft::ZipReader beforeZip,afterZip;
                bool same=saved&&beforeZip.open(src,&modelError)&&afterZip.open(modelDest,&modelError)&&
                    beforeZip.entries().size()==afterZip.entries().size();
                if(same)for(const auto& e:beforeZip.entries()){
                    const auto* other=afterZip.find(e.name);
                    if(!other){same=false;break;}
                    if(e.name!=model.slidePart(0)&&(other->crc!=e.crc||other->usize!=e.usize)){
                        same=false;break;
                    }
                }
                dung::pptmodel::PresentationModel reopenedModel;
                QByteArray savedXml;
                check(same&&reopenedModel.open(modelDest,&modelError)&&
                      reopenedModel.slideXml(0,&savedXml)&&savedXml==changedXml&&sourceFingerprint(src)==expected,
                      "Native model save changes only selected slide and preserves source");
                check(!model.saveCopy(src,&modelError)&&!model.saveCopy(modelDest,&modelError),
                      "Native model refuses overwrites");
            }
            const auto untouched=temp.filePath("native-model-untouched.pptx");
            dung::pptmodel::PresentationModel clean;
            check(clean.open(src)&&clean.saveCopy(untouched)&&sourceFingerprint(untouched)==expected,
                  "Unedited native model save is byte-identical to source");
            QByteArray cachedA,cachedB;
            check(clean.slideXml(0,&cachedA)&&clean.slideXml(0,&cachedB)&&cachedA==cachedB,
                  "Repeated native slide reads return identical original XML");
            if(!cachedA.isEmpty()){
                cachedB.append("local edit");
                QByteArray fresh;
                check(clean.slideXml(0,&fresh)&&fresh==cachedA,
                      "Caller mutations cannot modify the original XML cache");
            }
            dung::pptmodel::PresentationModel changing;
            QByteArray cachedBefore,stale;
            const bool warmed=changing.open(untouched)&&changing.slideXml(0,&cachedBefore);
            QFile modified(untouched);
            bool changedFile=modified.open(QIODevice::Append);
            if(changedFile){changedFile=modified.write("x")==1;modified.close();}
            check(warmed&&changedFile&&!changing.slideXml(0,&stale),
                  "Warm native XML cache refuses changed package source");

        }
        check(expected.size()==32,"capture SHA256 of actual PPTX");
        const QString changed=temp.filePath("changed-source.pptx");
        check(QFile::copy(src,changed),"make isolated source-change fixture");
        QFile changedFile(changed);
        if(changedFile.open(QIODevice::Append)){
            check(changedFile.write("changed")==7,"modify isolated source");
            changedFile.close();
        }else check(false,"open isolated source");
        const QString stale=temp.filePath("stale-output.pptx");
        check(!createRangeCopy(changed,stale,1,1,o,expected).ok&&!QFile::exists(stale),"stale transition source creates no output");
        check(!createClearAnimationCopy(changed,stale,1,expected).ok&&!QFile::exists(stale),"stale animation clear creates no output");
        check(!createAnimationSequenceCopy(changed,stale,1,{anim},expected).ok&&!QFile::exists(stale),"stale animation selection creates no output");
        check(!createMasterBackgroundCopy(changed,stale,QStringLiteral("ppt/slideMasters/slideMaster1.xml"),QStringLiteral("123ABC"),expected).ok&&!QFile::exists(stale),"stale master selection creates no output");
        const auto patched = createCopy(src, dst, 1, o,expected);
        if (!patched.ok) std::cerr << patched.error.toStdString() << '\n';
        check(patched.ok && slideEntries(dst, &error) == entries, "actual PPTX copy retains slide order");
        check(!createCopy(src, dst, 1, o).ok && !createCopy(src, src, 1, o).ok, "refuse overwrite");
        const auto badRange=temp.filePath(QStringLiteral("invalid-range.pptx"));
        check(!createRangeCopy(src,badRange,0,1,o).ok&&!QFile::exists(badRange),"invalid first slide creates no output");
        check(!createRangeCopy(src,badRange,2,1,o).ok&&!QFile::exists(badRange),"reversed range creates no output");
        check(!createRangeCopy(src,badRange,1,int(entries.size())+1,o).ok&&!QFile::exists(badRange),"out-of-range creates no output");
        const auto rangeDest=temp.filePath(QStringLiteral("range.pptx"));
        // A known native Morph compatibility wrapper is intentionally protected
        // from replacement by a basic transition. Test atomic refusal, then
        // use a supported range for the existing-destination regression.
        int batchLast=qMin(2,int(entries.size()));
        if(batchLast==2){
            ft::ZipReader rangeSource;QByteArray secondXml;
            if(rangeSource.open(src,&error)){
                const auto* second=rangeSource.find(entries[1]);
                if(second&&rangeSource.read(*second,&secondXml,&error)&&slideshow::nativeSlideTiming(secondXml).morphMs>0){
                    const auto refused=createRangeCopy(src,rangeDest,1,2,o,expected);
                    check(!refused.ok&&!QFile::exists(rangeDest)&&sourceFingerprint(src)==expected,
                          "Batch transition refuses protected Morph atomically and preserves source");
                    batchLast=1;
                }
            }
        }
        const auto batch=createRangeCopy(src,rangeDest,1,batchLast,o);
        if(!batch.ok)std::cerr<<batch.error.toStdString()<<'\n';
        check(batch.ok&&slideEntries(rangeDest,&error)==entries,"actual PPTX batch transition retains slide order");
        check(!createRangeCopy(src,rangeDest,1,1,o).ok,"refuse existing batch destination");
        const auto shapes = slideShapes(src, 1, &error);
        check(!shapes.isEmpty(),"enumerate shapes in actual PPTX");
        if (!shapes.isEmpty()) {
            anim.shapeId=shapes.first().id;
            const QString animDest=temp.filePath(QStringLiteral("animation.pptx"));
            const auto animation=createAnimationCopy(src,animDest,1,anim);
            if (!animation.ok) std::cerr << animation.error.toStdString() << '\n';
            check(animation.ok && slideEntries(animDest,&error)==entries,"actual PPTX animation copy");
            check(slideShapes(animDest,1,&error).isEmpty() && !error.isEmpty(),"reject adding to existing timing");
            const auto clearDest=temp.filePath("cleared-animation.pptx");
            const auto clearedCopy=createClearAnimationCopy(animDest,clearDest,1);
            check(clearedCopy.ok&&slideEntries(clearDest,&error)==entries&&!slideShapes(clearDest,1,&error).isEmpty(),"actual PPTX clear and enumerate again");
            check(!createClearAnimationCopy(animDest,clearDest,1).ok,"refuse overwriting cleared copy");
            const auto rangeClear=temp.filePath("clear-range.pptx");
            const int last=qMin(2,int(entries.size()));
            const auto animHash=sourceFingerprint(animDest);
            check(!createClearAnimationRangeCopy(animDest,rangeClear,0,last,animHash).ok&&!QFile::exists(rangeClear),"reject invalid clear range");
            check(!createClearAnimationRangeCopy(animDest,rangeClear,1,last,expected).ok&&!QFile::exists(rangeClear),"reject stale range clear");
            const auto batchClear=createClearAnimationRangeCopy(animDest,rangeClear,1,last,animHash);
            check(batchClear.ok&&slideEntries(rangeClear,&error)==entries&&!slideShapes(rangeClear,1,&error).isEmpty(),"range clear removes animation and retains slide order");
            check(sourceFingerprint(animDest)==animHash,"range clear preserves source bytes");
            check(!createClearAnimationRangeCopy(animDest,rangeClear,1,last,animHash).ok,"refuse overwrite range clear");
            const auto alreadyStatic=temp.filePath("clear-static.pptx");
            check(createClearAnimationRangeCopy(src,alreadyStatic,1,1,expected).ok,"range clear permits static slide");
            const auto recreated=temp.filePath("recreated-animation.pptx");
            check(clearedCopy.ok&&createAnimationCopy(clearDest,recreated,1,anim).ok,"create new animation after clearing");
        }
        const auto masters=masterEntries(src,&error);
        check(!masters.isEmpty(),"enumerate actual referenced masters");
        if (!masters.isEmpty()) {
            const QString masterDest=temp.filePath(QStringLiteral("master.pptx"));
            const auto patchedMaster=createMasterBackgroundCopy(src,masterDest,masters.first(),QStringLiteral("123ABC"));
            if (!patchedMaster.ok) std::cerr << patchedMaster.error.toStdString() << '\n';
            check(patchedMaster.ok && masterEntries(masterDest,&error)==masters && slideEntries(masterDest,&error)==entries,"real master copy retains relationships and slides");
            check(!createMasterBackgroundCopy(src,masterDest,masters.first(),QStringLiteral("123ABC")).ok,"refuse master overwrite");
        }
        QFile after(src); after.open(QIODevice::ReadOnly);
        check(after.readAll() == bytes, "source unchanged");
    }
    return errors ? 1 : 0;
}
