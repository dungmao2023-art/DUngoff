// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "PresentationModel.h"
#include "ThemeModel.h"
#include "PictureEffects.h"
#include "PlaceholderModel.h"
#include <QColor>
#include <QRectF>
#include <QDir>
#include <QSet>
#include <QImageReader>
#include <QImage>
#include <QBuffer>
#include <cmath>

namespace dung::pptmodel {
// A renderer-facing snapshot, independent of the editable XML bytes.
// Unsupported features are explicit diagnostics, not fabricated fidelity.
struct SceneTextRun {
    int start=0,length=0;
    QString family;
    qreal pt=0;
    QColor color;
    int bold=-1,italic=-1,underline=-1,strike=-1;
};
struct LinearShapeFill {
    QVector<QPair<qreal,QColor>> stops;
    int angle=0;
    bool scaled=true;
    bool operator==(const LinearShapeFill& other)const{
        return stops==other.stops&&angle==other.angle&&scaled==other.scaled;
    }
};
// Consume the complete gradFill. Support ordered linear stops with the
// existing DrawingML color transformations; never approximate path fills.
inline LinearShapeFill readLinearShapeFill(QXmlStreamReader& r,const ThemeContext& theme,bool* supported){
    const QString a="http://schemas.openxmlformats.org/drawingml/2006/main";
    LinearShapeFill fill;bool ok=true,hasStops=false,hasLine=false;
    const auto attrs=r.attributes();
    const auto rotate=attrs.value("rotWithShape"),flip=attrs.value("flip");
    if((!rotate.isEmpty()&&rotate!=QStringLiteral("1")&&rotate!=QStringLiteral("true"))||
       (!flip.isEmpty()&&flip!=QStringLiteral("none")))ok=false;
    while(r.readNextStartElement()){
        if(r.namespaceUri()!=a){ok=false;r.skipCurrentElement();continue;}
        if(r.name()==QStringLiteral("gsLst")&&!hasStops){
            hasStops=true;
            while(r.readNextStartElement()){
                if(r.namespaceUri()!=a||r.name()!=QStringLiteral("gs")){ok=false;r.skipCurrentElement();continue;}
                qreal pos=0;
                if(!drawingPercent(r.attributes().value("pos").toString(),&pos)||pos<0||pos>1)ok=false;
                QColor color;int count=0;
                while(r.readNextStartElement()){
                    if(r.namespaceUri()!=a){ok=false;r.skipCurrentElement();continue;}
                    bool unsupported=false;
                    const auto candidate=readDrawingColor(r,theme,&unsupported);
                    if(++count!=1||unsupported||!candidate.isValid())ok=false;
                    color=candidate;
                }
                if(count!=1||fill.stops.size()>=64||(!fill.stops.isEmpty()&&pos<=fill.stops.last().first))ok=false;
                else fill.stops.append({pos,color});
            }
        }else if(r.name()==QStringLiteral("lin")&&!hasLine){
            hasLine=true;bool angleOk=false;fill.angle=r.attributes().value("ang").toInt(&angleOk);
            const auto scaled=r.attributes().value("scaled");
            if(!angleOk||fill.angle<0||fill.angle>=21600000||
               (!scaled.isEmpty()&&scaled!=QStringLiteral("0")&&scaled!=QStringLiteral("1")&&scaled!=QStringLiteral("false")&&scaled!=QStringLiteral("true")))ok=false;
            fill.scaled=scaled!=QStringLiteral("0")&&scaled!=QStringLiteral("false");
            r.skipCurrentElement();
        }else{ok=false;r.skipCurrentElement();}
    }
    *supported=ok&&!r.hasError()&&hasStops&&hasLine&&fill.stops.size()>=2;
    return *supported?fill:LinearShapeFill{};
}
struct PictureShadow {
    QColor color;
    qreal blur=0,distance=0;
    int direction=0;
    bool rotate=true;
    bool operator==(const PictureShadow& other)const{
        return color==other.color&&blur==other.blur&&distance==other.distance&&direction==other.direction&&rotate==other.rotate;
    }
};
inline PictureShadow readPictureShadow(QXmlStreamReader& r,const ThemeContext& theme,bool* supported){
    const QString a="http://schemas.openxmlformats.org/drawingml/2006/main";
    PictureShadow shadow;bool ok=true;
    const auto at=r.attributes();
    auto emu=[&](const QString& key,qreal& value){
        if(!at.hasAttribute(key))return;
        bool valid=false;value=at.value(key).toDouble(&valid);
        if(!valid||!std::isfinite(value)||value<0||value>1270000)ok=false;
    };
    emu("blurRad",shadow.blur);emu("dist",shadow.distance);
    if(at.hasAttribute("dir")){
        bool valid=false;shadow.direction=at.value("dir").toInt(&valid);
        if(!valid||shadow.direction<0||shadow.direction>=21600000)ok=false;
    }
    for(const auto& key:{QStringLiteral("sx"),QStringLiteral("sy"),QStringLiteral("kx"),QStringLiteral("ky")}){
        if(!at.hasAttribute(key))continue;
        bool valid=false;const auto v=at.value(key).toInt(&valid);
        if(!valid||v!=(key.startsWith('s')?100000:0))ok=false;
    }
    const auto rotate=at.value("rotWithShape");
    if(!rotate.isEmpty()&&rotate!=QStringLiteral("0")&&rotate!=QStringLiteral("1")&&rotate!=QStringLiteral("false")&&rotate!=QStringLiteral("true"))ok=false;
    shadow.rotate=rotate!=QStringLiteral("0")&&rotate!=QStringLiteral("false");
    int count=0;
    while(r.readNextStartElement()){
        if(r.namespaceUri()!=a){ok=false;r.skipCurrentElement();continue;}
        bool unsupported=false;shadow.color=readDrawingColor(r,theme,&unsupported);
        if(++count!=1||unsupported||!shadow.color.isValid())ok=false;
    }
    *supported=ok&&!r.hasError()&&count==1;
    return *supported?shadow:PictureShadow{};
}
struct SceneNode {
    unsigned id=0;
    QString kind,name,text,geometry,mediaPart,fontFamily,creationId;
    QRectF bounds,groupChildBounds;
    QRectF imageCrop{0,0,1,1};
    QVector<PictureEffect> pictureEffects;
    QVector<SceneNode> children;
    QVector<SceneTextRun> textRuns;
    qreal rotation=0;
    qreal strokeEmu=9525,connectorBend=.5,roundRectAdjust=1./6.;
    bool connectorSupported=true;
    bool flipH=false,flipV=false,hidden=false;
    QColor fill,stroke,textColor;
    LinearShapeFill gradient;
    PictureShadow shadow;
    qreal fontPt=0;
    bool bold=false,hasTransform=false,inheritedTransform=false;
    PlaceholderKey placeholder;
    QString alignment="l",anchor="t";
    qreal insetLeft=91440,insetRight=91440,insetTop=45720,insetBottom=45720;
};
struct SlideScene {
    QSizeF pageEmu;
    QColor background=Qt::white;
    QString backgroundMediaPart;
    QVector<PictureEffect> backgroundPictureEffects;
    QVector<SceneNode> nodes;
    QStringList warnings;
};
// Background precedence is slide > layout > master. An explicit but
// unsupported fill must not silently inherit an unrelated solid background.
struct BackgroundChoice {bool present=false;QColor color;QString warning;};
inline BackgroundChoice solidBackground(const QByteArray& xml,const ThemeContext& theme){
    const QString p="http://schemas.openxmlformats.org/presentationml/2006/main",
        a="http://schemas.openxmlformats.org/drawingml/2006/main";
    QXmlStreamReader r(xml);int depth=0,bg=0,props=0,fill=0,ref=0,styleIndex=0;
    BackgroundChoice result;int colors=0;bool unsupported=false;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return {true,{},QStringLiteral("Invalid background XML")};
        if(r.isStartElement()){
            ++depth;
            const auto ns=r.namespaceUri(),name=r.name();
            if(depth==3&&ns==p&&name==QStringLiteral("bg")){
                if(result.present)return {true,{},QStringLiteral("Duplicate background")};
                result.present=true;bg=depth;
            }
            if(!bg)continue;
            if(depth==bg+1&&ns==p&&name==QStringLiteral("bgPr"))props=depth;
            else if(depth==bg+1&&ns==p&&name==QStringLiteral("bgRef")){
                ref=depth;bool ok=false;styleIndex=r.attributes().value("idx").toInt(&ok);
                if(!ok||styleIndex<1001)unsupported=true;
            }
            else if(props&&depth==props+1&&ns==a&&name==QStringLiteral("solidFill"))fill=depth;
            else if(props&&depth==props+1&&ns==a&&name==QStringLiteral("effectLst")){} // Empty effect list is normal.
            else if(((fill&&depth==fill+1)||(ref&&depth==ref+1))&&ns==a&&(name==QStringLiteral("srgbClr")||name==QStringLiteral("schemeClr"))){
                if(++colors!=1)unsupported=true;
                // Use the same DrawingML color decoder as picture effects.
                // It consumes the color element, including its transforms.
                bool colorUnsupported=false;
                const auto raw=r.attributes().value("val").toString();
                if(name==QStringLiteral("srgbClr")&&raw.size()!=6)colorUnsupported=true;
                result.color=readDrawingColor(r,theme,&colorUnsupported);
                --depth;
                // Page backgrounds are currently composited as opaque
                // surfaces, including during Morph. Do not claim alpha fidelity.
                if(colorUnsupported||!result.color.isValid()||result.color.alpha()!=255)unsupported=true;
            }else if(depth>bg)unsupported=true;
        }else if(r.isEndElement()){
            if(depth==fill)fill=0;
            if(depth==ref){result.color=theme.backgroundStyleColor(styleIndex,result.color);ref=0;}
            if(depth==props)props=0;
            if(depth==bg)bg=0;
            --depth;
        }
    }
    if(r.hasError())return {true,{},QStringLiteral("Invalid background XML")};
    if(result.present&&(unsupported||colors!=1||!result.color.isValid())){
        result.color=QColor();result.warning=QStringLiteral("Background fill not resolved");
    }
    return result;
}
inline BackgroundChoice inheritedBackground(const QByteArray& slide,const QByteArray& layout,const QByteArray& master,const ThemeContext& theme){
    auto result=solidBackground(slide,theme);
    if(!result.present&&!layout.isEmpty())result=solidBackground(layout,theme);
    if(!result.present&&!master.isEmpty())result=solidBackground(master,theme);
    return result;
}
// A conservative first image-background path: internal raster, stretch
// to page, no tile, crop, color transform or external relationship.
inline QString simpleBackgroundImageId(const QByteArray& xml, const ThemeContext* theme=nullptr, QVector<PictureEffect>* effects=nullptr){
    const QString p="http://schemas.openxmlformats.org/presentationml/2006/main",
        a="http://schemas.openxmlformats.org/drawingml/2006/main",
        rel="http://schemas.openxmlformats.org/officeDocument/2006/relationships";
    QXmlStreamReader r(xml);int depth=0,bg=0,props=0,fill=0,stretch=0;
    QString id;bool seen=false,valid=true,hasStretch=false;
    if(effects)effects->clear();
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return {};
        if(r.isStartElement()){
            if(++depth>96)return {};
            const auto ns=r.namespaceUri(),name=r.name();
            if(depth==3&&ns==p&&name==QStringLiteral("bg")){if(seen)return {};seen=true;bg=depth;}
            if(!bg||depth==bg)continue;
            if(depth==bg+1&&ns==p&&name==QStringLiteral("bgPr"))props=depth;
            else if(props&&depth==props+1&&ns==a&&name==QStringLiteral("blipFill"))fill=depth;
            else if(props&&depth==props+1&&ns==a&&name==QStringLiteral("effectLst")){}
            else if(fill&&depth==fill+1&&ns==a&&name==QStringLiteral("blip")){
                if(!id.isEmpty()||!r.attributes().value(rel,"link").isEmpty())valid=false;
                id=r.attributes().value(rel,"embed").toString();
                if(theme&&effects){
                    bool unsupported=false;
                    *effects=readPictureEffects(r,*theme,&unsupported);
                    if(unsupported)valid=false;
                    --depth;
                }
            }else if(fill&&depth==fill+1&&ns==a&&name==QStringLiteral("stretch")){
                if(hasStretch)valid=false;hasStretch=true;stretch=depth;
            }else if(((stretch&&depth==stretch+1&&name==QStringLiteral("fillRect"))||
                       (fill&&depth==fill+1&&name==QStringLiteral("srcRect")))&&ns==a){
                for(const auto& attr:r.attributes()){
                    bool ok=false;const int n=attr.value().toInt(&ok);
                    if(!ok||n!=0||!attr.namespaceUri().isEmpty()||
                       (attr.name()!=QStringLiteral("l")&&attr.name()!=QStringLiteral("t")&&attr.name()!=QStringLiteral("r")&&attr.name()!=QStringLiteral("b")))valid=false;
                }
            }else valid=false;
        }else if(r.isEndElement()){
            if(depth==stretch)stretch=0;if(depth==fill)fill=0;if(depth==props)props=0;if(depth==bg)bg=0;--depth;
        }
    }
    return !r.hasError()&&valid&&hasStretch?id:QString();
}
inline QString backgroundImagePart(const PresentationModel& model,const QString& owner,const QString& id){
    if(owner.isEmpty()||id.isEmpty())return {};
    const QFileInfo info(owner);
    QByteArray xml;
    if(!model.readPart(info.path()+"/_rels/"+info.fileName()+".rels",&xml,nullptr,4LL*1024*1024))return {};
    const QString ns="http://schemas.openxmlformats.org/package/2006/relationships",
        imageType="http://schemas.openxmlformats.org/officeDocument/2006/relationships/image";
    QXmlStreamReader r(xml);int depth=0;QString part;bool seen=false;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return {};
        if(r.isStartElement()){
            if(++depth==1&&(r.namespaceUri()!=ns||r.name()!=QStringLiteral("Relationships")))return {};
            if(depth!=2||r.namespaceUri()!=ns||r.name()!=QStringLiteral("Relationship")||r.attributes().value("Id")!=id)continue;
            const auto at=r.attributes();
            if(seen||at.value("Type")!=imageType||(!at.value("TargetMode").isEmpty()&&at.value("TargetMode")!=QStringLiteral("Internal")))return {};
            seen=true;const auto raw=at.value("Target").toString();
            if(raw.isEmpty()||raw.contains(':')||raw.contains(QLatin1Char(0x5c))||raw.contains('%')||raw.contains('?')||raw.contains('#'))return {};
            part=QDir::cleanPath(raw.startsWith('/')?raw.mid(1):info.path()+"/"+raw);
            if(!part.startsWith("ppt/media/"))return {};
        }else if(r.isEndElement())--depth;
    }
    return r.hasError()?QString():part;
}
inline bool readScene(const PresentationModel& model,int index,SlideScene* out,QString* error=nullptr){
    auto fail=[&](const QString& why){if(error)*error=why;return false;};
    if(!out)return fail("Missing scene output.");
    QByteArray xml;
    if(!model.slideXml(index,&xml,error))return false;
    const QString p="http://schemas.openxmlformats.org/presentationml/2006/main",
        a="http://schemas.openxmlformats.org/drawingml/2006/main",
        rel="http://schemas.openxmlformats.org/officeDocument/2006/relationships",
        pr="http://schemas.openxmlformats.org/package/2006/relationships";
    SlideScene scene;scene.pageEmu=model.pageEmu();
    const auto theme=loadTheme(model,index);
    QByteArray layoutXml,masterXml;
    QVector<PlaceholderPose> layoutPoses,masterPoses;
    if(!theme.layout.isEmpty()&&model.readPart(theme.layout,&layoutXml))layoutPoses=placeholderPoses(layoutXml);
    if(!theme.master.isEmpty()&&model.readPart(theme.master,&masterXml))masterPoses=placeholderPoses(masterXml);
    auto warn=[&](const QString& value){if(!scene.warnings.contains(value))scene.warnings.append(value);};
    const auto background=inheritedBackground(xml,layoutXml,masterXml,theme);
    if(background.color.isValid())scene.background=background.color;
    if(!background.warning.isEmpty()){
        // Choose the same inheritance source as solid backgrounds, never
        // falling through an explicitly unsupported slide fill.
        QByteArray ownerXml=xml;QString owner=model.slidePart(index);
        if(!solidBackground(xml,theme).present){
            ownerXml=layoutXml;owner=theme.layout;
            if(!solidBackground(layoutXml,theme).present){ownerXml=masterXml;owner=theme.master;}
        }
        scene.backgroundMediaPart=backgroundImagePart(model,owner,simpleBackgroundImageId(ownerXml,&theme,&scene.backgroundPictureEffects));
        if(scene.backgroundMediaPart.isEmpty())warn(background.warning);
    }
    QHash<QString,QString> media;
    const QFileInfo slide(model.slidePart(index));
    QByteArray relationships;
    if(model.readPart(slide.path()+"/_rels/"+slide.fileName()+".rels",&relationships,nullptr,4LL*1024*1024)){
        QXmlStreamReader rr(relationships);
        while(!rr.atEnd()){
            rr.readNext();
            if(rr.isDTD())return fail("DTD in relationships.");
            if(!rr.isStartElement()||rr.namespaceUri()!=pr||rr.name()!=QStringLiteral("Relationship"))continue;
            const auto attrs=rr.attributes();
            if(attrs.value("Type")!=rel+"/image")continue;
            if(attrs.value("TargetMode")==QStringLiteral("External")){warn("External image not loaded");continue;}
            const auto raw=attrs.value("Target").toString(),id=attrs.value("Id").toString();
            if(raw.contains(':')||raw.contains('\\')||raw.contains('%')||raw.contains('?')||raw.contains('#')||id.isEmpty())continue;
            const auto path=QDir::cleanPath(raw.startsWith('/')?raw.mid(1):slide.path()+"/"+raw);
            if(!path.startsWith("ppt/media/"))continue;
            if(media.contains(id))return fail("Duplicate image relationship.");
            media.insert(id,path);
        }
        if(rr.hasError())return fail(rr.errorString());
    }
    QXmlStreamReader r(xml);
    int depth=0,tree=0,obj=0,props=0,xf=0,nv=0,paragraph=0,textDepth=0,fillDepth=0,lineDepth=0,bg=0,textProps=0;
    bool root=false,off=false,ext=false;
    SceneNode node;
    SceneTextRun run;int runDepth=0;
    QSet<unsigned> ids;
    struct GroupFrame {SceneNode node;int obj;bool off,ext;};
    QVector<GroupFrame> parents;int objectCount=0;
    auto num=[](const QXmlStreamAttributes& at,const QString& key,qreal* n){
        bool ok=false;const qreal v=at.value(key).toDouble(&ok);
        if(!ok||!std::isfinite(v)||qAbs(v)>1e9)return false;*n=v;return true;
    };
    while(!r.atEnd()){
        r.readNext();
        if(r.isDTD())return fail("DTD in slide.");
        if(r.isStartElement()){
            if(++depth>96)return fail("Slide XML nesting limit.");
            const auto ns=r.namespaceUri(),name=r.name();const auto at=r.attributes();
            if(depth==1){root=ns==p&&name==QStringLiteral("sld");if(!root)return fail("Not a slide.");}
            if(depth==3&&ns==p&&name==QStringLiteral("bg"))bg=depth;
            if(bg)continue;
            if(depth==3&&ns==p&&name==QStringLiteral("spTree"))tree=depth;
            if(tree&&ns==p&&(depth==tree+1||(obj&&node.kind=="grpSp"&&depth==obj+1))){
                if(name==QStringLiteral("sp")||name==QStringLiteral("pic")||name==QStringLiteral("cxnSp")||name==QStringLiteral("grpSp")||name==QStringLiteral("graphicFrame")){
                    if(++objectCount>4096||parents.size()>=16)return fail("Slide object or group nesting limit.");
                    if(obj){parents.append({std::move(node),obj,off,ext});}
                    obj=depth;node={};node.kind=name.toString();off=ext=false;
                    props=xf=nv=paragraph=textDepth=fillDepth=lineDepth=textProps=runDepth=0;
                    if(node.kind=="graphicFrame")warn("Graphic frame requires extended renderer");
                }
            }
            if(!obj)continue;
            if(depth==obj+2&&ns==p&&name==QStringLiteral("cNvPr")){
                bool ok=false;node.id=at.value("id").toUInt(&ok);
                if(!ok||!node.id||ids.contains(node.id))return fail("Invalid or duplicate shape ID.");
                nv=depth;node.name=at.value("name").toString();
                node.hidden=at.value("hidden")==QStringLiteral("1")||at.value("hidden")==QStringLiteral("true");
            }
            if(nv&&ns==QStringLiteral("http://schemas.microsoft.com/office/drawing/2014/main")&&name==QStringLiteral("creationId"))
                node.creationId=at.value("id").toString().toUpper();
            if(depth==obj+3&&ns==p&&name==QStringLiteral("ph"))node.placeholder=placeholderKey(at);
            if(depth==obj+1&&ns==p&&(name==QStringLiteral("spPr")||name==QStringLiteral("grpSpPr")))props=depth;
            if((props&&depth==props+1&&ns==a&&name==QStringLiteral("xfrm"))||(depth==obj+1&&ns==p&&name==QStringLiteral("xfrm"))){
                xf=depth;
                if(at.hasAttribute("rot")){qreal v;if(!num(at,"rot",&v))return fail("Invalid rotation.");node.rotation=v/60000.;}
                node.flipH=at.value("flipH")==QStringLiteral("1")||at.value("flipH")==QStringLiteral("true");
                node.flipV=at.value("flipV")==QStringLiteral("1")||at.value("flipV")==QStringLiteral("true");
            }
            if(xf&&depth==xf+1&&ns==a){
                qreal x,y;
                if(name==QStringLiteral("off")){if(!num(at,"x",&x)||!num(at,"y",&y))return fail("Invalid offset.");node.bounds.moveTopLeft({x,y});off=true;}
                if(name==QStringLiteral("ext")){if(!num(at,"cx",&x)||!num(at,"cy",&y)||x<0||y<0)return fail("Invalid extent.");node.bounds.setSize({x,y});ext=true;}
                if(node.kind=="grpSp"&&name==QStringLiteral("chOff")){if(!num(at,"x",&x)||!num(at,"y",&y))return fail("Invalid group child offset.");node.groupChildBounds.moveTopLeft({x,y});}
                if(node.kind=="grpSp"&&name==QStringLiteral("chExt")){if(!num(at,"cx",&x)||!num(at,"cy",&y)||x<=0||y<=0)return fail("Invalid group child extent.");node.groupChildBounds.setSize({x,y});}
            }
            if(props&&depth==props+1&&ns==a){
                if(name==QStringLiteral("prstGeom"))node.geometry=at.value("prst").toString();
                if(name==QStringLiteral("custGeom"))warn("Custom geometry not resolved");
                if(name==QStringLiteral("solidFill"))fillDepth=depth;
                if(name==QStringLiteral("ln")){
                    lineDepth=depth;qreal w=0;
                    if(at.hasAttribute("w")&&num(at,"w",&w)&&w>=0)node.strokeEmu=w;
                }
                if(name==QStringLiteral("gradFill")){
                    bool supported=false;node.gradient=readLinearShapeFill(r,theme,&supported);
                    if(!supported)warn("Complex shape gradient not resolved");
                    --depth;continue;
                }
                if(name==QStringLiteral("pattFill"))warn("Complex shape fill not resolved");
            }
            if(node.geometry=="roundRect"&&props&&depth==props+3&&ns==a&&name==QStringLiteral("gd")&&at.value("name")==QStringLiteral("adj")){
                const auto formula=at.value("fmla").toString();
                bool valid=false;const auto adjust=formula.mid(4).toDouble(&valid);
                if(formula.startsWith("val ")&&valid&&std::isfinite(adjust))
                    node.roundRectAdjust=qBound(qreal(0),adjust/100000.,qreal(.5));
                else warn("Rounded rectangle adjustment not resolved");
            }
            if(node.kind=="cxnSp"&&props&&ns==a){
                if(name==QStringLiteral("gd")&&at.value("name")==QStringLiteral("adj1")){
                    const auto formula=at.value("fmla").toString();
                    bool ok=false;const auto bend=formula.mid(4).toDouble(&ok);
                    if(formula.startsWith("val ")&&ok&&std::isfinite(bend)&&bend>=0&&bend<=100000)node.connectorBend=bend/100000.;
                    else node.connectorSupported=false;
                }
                if(name==QStringLiteral("headEnd")||name==QStringLiteral("tailEnd")){
                    const auto type=at.value("type");
                    if(!type.isEmpty()&&type!=QStringLiteral("none"))node.connectorSupported=false;
                }
                if(name==QStringLiteral("prstDash")&&at.value("val")!=QStringLiteral("solid"))node.connectorSupported=false;
                if(name==QStringLiteral("custGeom")||name==QStringLiteral("custDash"))node.connectorSupported=false;
            }
            if(ns==a&&(name==QStringLiteral("srgbClr")||name==QStringLiteral("schemeClr")||
                      name==QStringLiteral("prstClr")||name==QStringLiteral("sysClr"))){
                const bool shapeColor=fillDepth&&depth==fillDepth+1;
                const bool lineColor=lineDepth&&depth==lineDepth+2;
                const bool textColor=textProps&&depth==textProps+2;
                if(shapeColor||lineColor||textColor){
                    bool unsupported=false;
                    const auto c=readDrawingColor(r,theme,&unsupported);
                    if(!c.isValid()||unsupported)warn("Color not resolved");
                    if(shapeColor)node.fill=c;
                    if(lineColor)node.stroke=c;
                    if(textColor){if(!node.textColor.isValid())node.textColor=c;if(runDepth)run.color=c;}
                    --depth;continue;
                }
            }
            // Until the shadow renderer can extend the painted bounds safely,
            // never report these omitted authored effects as complete coverage.
            if(ns==a&&name==QStringLiteral("outerShdw")){
                if(node.kind=="pic"&&props&&depth==props+2&&parents.isEmpty()){
                    bool supported=false;node.shadow=readPictureShadow(r,theme,&supported);
                    if(!supported)warn("Picture outer shadow parameters not resolved");
                    --depth;continue;
                }
                if(node.kind=="sp"&&runDepth&&textProps&&depth==textProps+2&&parents.isEmpty()){
                    bool supported=false;node.shadow=readPictureShadow(r,theme,&supported);
                    if(!supported)warn("Text outer shadow parameters not resolved");
                    --depth;continue;
                }
                warn(textProps?QStringLiteral("Text outer shadow not resolved"):QStringLiteral("Shape or grouped picture outer shadow not resolved"));
            }
            if(ns==a&&(name==QStringLiteral("innerShdw")||name==QStringLiteral("glow")||
                       name==QStringLiteral("reflection")||name==QStringLiteral("softEdge")||
                       name==QStringLiteral("blur")))warn("Shape or text effect not resolved");
            if(ns==a&&(name==QStringLiteral("tint")||name==QStringLiteral("shade")||name==QStringLiteral("lumMod")||name==QStringLiteral("lumOff")||name==QStringLiteral("alpha")))warn("Color transform not resolved");
            if(textProps&&depth==textProps+1&&ns==a&&name==QStringLiteral("latin")){
                const auto family=theme.font(at.value("typeface").toString());
                if(node.fontFamily.isEmpty())node.fontFamily=family;
                if(runDepth)run.family=family;
            }
            if(node.kind=="pic"&&depth==obj+2&&ns==a&&name==QStringLiteral("srcRect")){
                auto fraction=[&](const QString& key,qreal* out){
                    *out=0;if(!at.hasAttribute(key))return true;
                    QString raw=at.value(key).toString();const bool percent=raw.endsWith('%');
                    if(percent)raw.chop(1);
                    bool ok=false;const auto value=raw.toDouble(&ok)/(percent?100.:100000.);
                    if(!ok||!std::isfinite(value)||value<0||value>=1)return false;
                    *out=value;return true;
                };
                qreal l,t,right,b;
                if(fraction("l",&l)&&fraction("t",&t)&&fraction("r",&right)&&fraction("b",&b)&&l+right<1&&t+b<1)
                    node.imageCrop=QRectF(l,t,1-l-right,1-t-b);
                else warn("Picture crop requires unsupported outsets or invalid rectangle");
            }
            if(node.kind=="pic"&&ns==a&&name==QStringLiteral("blip")&&depth==obj+2){
                node.mediaPart=media.value(at.value(rel,"embed").toString());
                bool unsupported=false;
                node.pictureEffects=readPictureEffects(r,theme,&unsupported);
                if(unsupported)warn("Unsupported picture effect");
                --depth;continue;
            }
            if(node.kind=="sp"&&ns==a&&name==QStringLiteral("bodyPr")&&depth==obj+2){
                if(at.hasAttribute("anchor"))node.anchor=at.value("anchor").toString();
                auto inset=[&](const QString& key,qreal& value){qreal v=0;if(at.hasAttribute(key)&&num(at,key,&v)&&v>=0)value=v;};
                inset("lIns",node.insetLeft);inset("rIns",node.insetRight);inset("tIns",node.insetTop);inset("bIns",node.insetBottom);
            }
            if(node.kind=="sp"&&ns==a&&name==QStringLiteral("p")){
                paragraph=depth;if(!node.text.isEmpty())node.text+='\n';
            }
            if(paragraph&&depth==paragraph+1&&ns==a&&name==QStringLiteral("pPr")&&node.text.isEmpty()&&at.hasAttribute("algn"))node.alignment=at.value("algn").toString();
            if(paragraph&&depth==paragraph+1&&ns==a&&(name==QStringLiteral("r")||name==QStringLiteral("fld"))){
                runDepth=depth;run={};run.start=int(node.text.size());
            }
            if(paragraph&&ns==a&&name==QStringLiteral("rPr")){
                textProps=depth;
                if(runDepth){
                    bool ok=false;const auto size=at.value("sz").toDouble(&ok);
                    if(ok&&size>0&&size<=40000)run.pt=size/100.;
                    auto flag=[&](const QString& key){if(!at.hasAttribute(key))return -1;
                        return at.value(key)==QStringLiteral("1")||at.value(key)==QStringLiteral("true")?1:0;};
                    run.bold=flag("b");run.italic=flag("i");
                    if(at.hasAttribute("u"))run.underline=at.value("u")!=QStringLiteral("none");
                    if(at.hasAttribute("strike"))run.strike=at.value("strike")!=QStringLiteral("noStrike");
                }
                if(node.fontPt==0){bool ok=false;const auto size=at.value("sz").toDouble(&ok);if(ok&&size>0&&size<=40000)node.fontPt=size/100.;node.bold=at.value("b")==QStringLiteral("1");}
            }
            if(paragraph&&ns==a&&name==QStringLiteral("t"))textDepth=depth;
            if(paragraph&&ns==a&&name==QStringLiteral("br"))node.text+='\n';
        }else if(r.isCharacters()&&textDepth){
            if(node.text.size()+r.text().size()>1024*1024)return fail("Shape text limit.");
            node.text+=r.text().toString();
        }else if(r.isEndElement()){
            if(depth==runDepth){
                run.length=int(node.text.size())-run.start;
                if(run.length>0){if(node.textRuns.size()>=16384)return fail("Text run limit.");node.textRuns.append(run);}
                runDepth=0;
            }
            if(depth==nv)nv=0;
            if(depth==textDepth)textDepth=0;if(depth==textProps)textProps=0;
            if(depth==paragraph)paragraph=0;if(depth==xf)xf=0;if(depth==props)props=0;
            if(depth==fillDepth)fillDepth=0;if(depth==lineDepth)lineDepth=0;
            if(depth==bg)bg=0;
            if(depth==obj){
                if(!node.id||ids.contains(node.id))return fail("Missing or duplicate shape ID.");
                ids.insert(node.id);node.hasTransform=off&&ext;
                if(!node.hasTransform&&node.placeholder.present&&!off&&!ext){
                    const auto inherited=inheritedPose(layoutPoses,masterPoses,node.placeholder);
                    if(inherited.valid){node.bounds=inherited.bounds;node.rotation=inherited.rotation;
                        node.flipH=inherited.flipH;node.flipV=inherited.flipV;
                        node.hasTransform=true;node.inheritedTransform=true;}
                }
                if(node.kind=="cxnSp"&&node.hasTransform){
                    // Horizontal and vertical connectors legitimately have a zero
                    // extent. Reserve a thin surface for the line's actual stroke.
                    if(node.bounds.width()==0)node.bounds.adjust(-qMax(qreal(1),node.strokeEmu)/2,0,qMax(qreal(1),node.strokeEmu)/2,0);
                    if(node.bounds.height()==0)node.bounds.adjust(0,-qMax(qreal(1),node.strokeEmu)/2,0,qMax(qreal(1),node.strokeEmu)/2);
                    if(!node.connectorSupported||(node.geometry!="line"&&node.geometry!="bentConnector3"))
                        warn("Connector style or geometry not resolved");
                }
                if(!node.hasTransform)warn("Object requires inherited layout geometry");
                if(node.kind=="pic"&&node.mediaPart.isEmpty())warn("Embedded picture unavailable");
                if(node.kind=="sp"&&node.shadow.color.isValid()&&
                   (node.textRuns.size()!=1||node.textRuns.first().start!=0||node.textRuns.first().length!=node.text.size())){
                    node.shadow=PictureShadow{};warn("Mixed text-run outer shadow not resolved");
                }
                if(node.fontFamily.isEmpty())node.fontFamily=theme.minorLatin;
                if(node.kind=="grpSp"&&(node.groupChildBounds.isEmpty()||node.children.isEmpty()))warn("Group child geometry not resolved");
                if(parents.isEmpty()){scene.nodes.append(std::move(node));obj=0;}
                else{
                    auto parent=parents.takeLast();parent.node.children.append(std::move(node));
                    node=std::move(parent.node);obj=parent.obj;off=parent.off;ext=parent.ext;
                    props=xf=nv=paragraph=textDepth=fillDepth=lineDepth=textProps=0;
                }
            }
            if(depth==tree)tree=0;--depth;
        }
    }
    if(!root||r.hasError())return fail(r.errorString());
    *out=std::move(scene);if(error)error->clear();return true;
}
inline QImage decodeSceneImage(const PresentationModel& model,const QString& part,QSize target){
    if(!part.startsWith("ppt/media/")||target.isEmpty())return {};
    QByteArray bytes;
    if(!model.readPart(part,&bytes,nullptr,64LL*1024*1024))return {};
    QBuffer buffer(&bytes);if(!buffer.open(QIODevice::ReadOnly))return {};
    QImageReader reader(&buffer);const auto format=reader.format().toLower();
    if(format!="png"&&format!="jpeg"&&format!="bmp"&&format!="webp"&&format!="gif")return {};
    const auto size=reader.size();
    if(size.isEmpty()||qint64(size.width())*size.height()>40000000)return {};
    target=target.boundedTo(QSize(2048,2048));
    if(size.width()>target.width()||size.height()>target.height())
        reader.setScaledSize(size.scaled(target,Qt::KeepAspectRatio));
    return reader.read();
}
}
