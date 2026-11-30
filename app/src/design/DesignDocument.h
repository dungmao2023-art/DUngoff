// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QColor>
#include "../graphics/ImagePixels.h"
#include <QImage>
#include <QImageReader>
#include <QBuffer>
#include <QFile>
#include <QSaveFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRectF>
#include <QSet>
#include <QHash>
#include <QVector>
#include <QtMath>
#include <cmath>

namespace dung::design {
struct Node {
    int id=0,group=0;
    bool locked=false,hidden=false;
    QString layerName;
    QString kind="rect",text;
    QRectF bounds{0,0,200,100};
    QColor fill="#DDE8FA",stroke="#315B98",ink="#17294D";
    qreal rotation=0;
    int opacity=100;
    bool gradient=false,shapeShadow=false;
    QColor fillEnd="#FFFFFF",shadowColor=QColor(0,0,0,70);
    int gradientAngle=90,strokeWidth=2,cornerRadius=8,shadowOffset=6,strokeStyle=0; // solid/dash/dot
    int font=28;
    QString fontFamily;
    bool bold=false,italic=false,underline=false,textShadow=false;
    int textAlign=1; // 0 left, 1 center, 2 right
    int verticalAlign=1; // 0 top, 1 center, 2 bottom
    int letterSpacing=0;
    QImage image;
    dung::graphics::Adjustments adjustments;
    QRectF crop{0,0,1,1};
};
struct Link {
    int from=0,to=0;
    QColor color="#315B98";
    int route=0; // 0 straight, 1 orthogonal, 2 curved
    bool operator==(const Link& o)const{return from==o.from&&to==o.to&&color==o.color&&route==o.route;}
};
struct Document {
    QSize page{1280,720};
    QColor background=Qt::white;
    QVector<Node> nodes; // bottom to top
    QVector<Link> links; // directed edges, rendered behind nodes
    int nextId=1;
    bool diagram=false;
};
inline bool valid(const Document& d){
    if(d.page.width()<100||d.page.height()<100||d.page.width()>4096||d.page.height()>4096||
       !d.background.isValid()||d.nodes.size()>256||d.links.size()>512||d.nextId<1||d.nextId>=1000000000)return false;
    QSet<int> ids;QHash<int,int> groups;QHash<int,bool> groupLocks,groupVisibility;qint64 pixels=0;
    for(const auto& n:d.nodes){
        if(n.id<=0||n.id>=d.nextId||ids.contains(n.id)||n.text.size()>16000||n.layerName.size()>128||
           !n.fill.isValid()||!n.stroke.isValid()||!n.ink.isValid()||n.font<6||n.font>256||
           n.opacity<0||n.opacity>100||!n.fillEnd.isValid()||!n.shadowColor.isValid()||n.gradientAngle<0||n.gradientAngle>360||n.strokeWidth<0||n.strokeWidth>40||
           n.cornerRadius<0||n.cornerRadius>100||n.shadowOffset<0||n.shadowOffset>40||n.strokeStyle<0||n.strokeStyle>2||
           n.fontFamily.size()>256||n.textAlign<0||n.textAlign>2||n.verticalAlign<0||n.verticalAlign>2||n.letterSpacing<0||n.letterSpacing>20||
           !std::isfinite(n.rotation)||qAbs(n.rotation)>36000||
           (n.kind!="rect"&&n.kind!="ellipse"&&n.kind!="text"&&n.kind!="image"&&n.kind!="arrow"&&n.kind!="diamond"))return false;
        for(qreal v:{n.bounds.x(),n.bounds.y(),n.bounds.width(),n.bounds.height()})
            if(!std::isfinite(v)||qAbs(v)>32768)return false;
        if(n.bounds.width()<4||n.bounds.height()<4)return false;
        if(n.kind=="image"){
            if(n.image.isNull()||n.image.width()>2048||n.image.height()>2048||!n.adjustments.valid())return false;
            if(!std::isfinite(n.crop.x())||!std::isfinite(n.crop.y())||!std::isfinite(n.crop.width())||!std::isfinite(n.crop.height())||
               n.crop.left()<0||n.crop.top()<0||n.crop.right()>1.0000001||n.crop.bottom()>1.0000001||n.crop.width()<.01||n.crop.height()<.01)return false;
            pixels+=qint64(n.image.width())*n.image.height();
            if(pixels>16000000)return false;
        }else if(!n.image.isNull())return false;
        if(n.group<0||n.group>=d.nextId)return false;
        if(n.group){++groups[n.group];if(groupLocks.contains(n.group)&&groupLocks.value(n.group)!=n.locked)return false;groupLocks.insert(n.group,n.locked);if(groupVisibility.contains(n.group)&&groupVisibility.value(n.group)!=n.hidden)return false;groupVisibility.insert(n.group,n.hidden);}
        ids.insert(n.id);
    }
    for(auto it=groups.constBegin();it!=groups.constEnd();++it)if(it.value()<2||ids.contains(it.key()))return false;
    QSet<quint64> pairs;
    for(const auto& e:d.links){
        if(e.from==e.to||!ids.contains(e.from)||!ids.contains(e.to)||!e.color.isValid()||e.route<0||e.route>2)return false;
        const auto key=(quint64(e.from)<<32)|quint32(e.to);
        if(pairs.contains(key))return false;pairs.insert(key);
    }
    return true;
}
inline QImage readImage(QIODevice* device){
    QImageReader r(device);r.setAutoTransform(true);
    const auto s=r.size();
    if(s.isEmpty()||qint64(s.width())*s.height()>40000000)return {};
    if(s.width()>2048||s.height()>2048)r.setScaledSize(s.scaled(QSize(2048,2048),Qt::KeepAspectRatio));
    const auto image=r.read();
    return image.width()<=2048&&image.height()<=2048?image:QImage();
}
inline QByteArray encode(const Document& d){
    if(!valid(d))return {};
    QJsonArray list;
    for(const auto& n:d.nodes){
        QJsonObject o{{"id",n.id},{"group",n.group},{"locked",n.locked},{"hidden",n.hidden},{"layerName",n.layerName},{"kind",n.kind},{"text",n.text},{"x",n.bounds.x()},{"y",n.bounds.y()},
          {"w",n.bounds.width()},{"h",n.bounds.height()},{"rotation",n.rotation},{"font",n.font},{"opacity",n.opacity},
          {"fill",n.fill.name(QColor::HexArgb)},{"stroke",n.stroke.name(QColor::HexArgb)},{"ink",n.ink.name(QColor::HexArgb)},
          {"fontFamily",n.fontFamily},{"bold",n.bold},{"italic",n.italic},{"underline",n.underline},{"textShadow",n.textShadow},
          {"textAlign",n.textAlign},{"verticalAlign",n.verticalAlign},{"letterSpacing",n.letterSpacing},
          {"gradient",n.gradient},{"shapeShadow",n.shapeShadow},{"fillEnd",n.fillEnd.name(QColor::HexArgb)},{"shadowColor",n.shadowColor.name(QColor::HexArgb)},
          {"gradientAngle",n.gradientAngle},{"strokeWidth",n.strokeWidth},{"cornerRadius",n.cornerRadius},{"shadowOffset",n.shadowOffset},{"strokeStyle",n.strokeStyle}};
        if(!n.image.isNull()){
            QByteArray bytes;QBuffer buffer(&bytes);buffer.open(QIODevice::WriteOnly);
            if(!n.image.save(&buffer,"PNG"))return {};
            o.insert("png",QString::fromLatin1(bytes.toBase64()));
            const auto& a=n.adjustments;
            o.insert("adjust",QJsonObject{{"brightness",a.brightness},{"contrast",a.contrast},{"saturation",a.saturation},{"opacity",a.opacity},
                {"gray",a.gray},{"flipH",a.flipH},{"flipV",a.flipV}});
            o.insert("crop",QJsonArray{n.crop.x(),n.crop.y(),n.crop.width(),n.crop.height()});
        }
        list.append(o);
    }
    QJsonArray edges;
    for(const auto& e:d.links)edges.append(QJsonObject{{"from",e.from},{"to",e.to},{"color",e.color.name(QColor::HexArgb)},{"route",e.route}});
    const auto result=QJsonDocument(QJsonObject{{"format","dung-design"},{"version",10},{"width",d.page.width()},
      {"height",d.page.height()},{"background",d.background.name(QColor::HexArgb)},{"diagram",d.diagram},
      {"nextId",d.nextId},{"nodes",list},{"links",edges}}).toJson(QJsonDocument::Compact);
    return result.size()<=96LL*1024*1024?result:QByteArray();
}
inline bool decode(const QByteArray& bytes,Document* out){
    if(!out||bytes.isEmpty()||bytes.size()>96LL*1024*1024)return false;
    QJsonParseError error;const auto json=QJsonDocument::fromJson(bytes,&error);
    if(error.error!=QJsonParseError::NoError||!json.isObject())return false;
    const auto o=json.object();
    const int version=o.value("version").toInt();
    if(o.value("format").toString()!="dung-design"||(version<1||version>10)||!o.value("nodes").isArray())return false;
    if(version>=2&&!o.value("links").isArray())return false;
    Document d;d.page={o.value("width").toInt(),o.value("height").toInt()};
    d.background=QColor(o.value("background").toString());d.diagram=o.value("diagram").toBool();d.nextId=o.value("nextId").toInt();
    const auto list=o.value("nodes").toArray();if(list.size()>256)return false;
    qint64 total=0;
    for(const auto& item:list){
        if(!item.isObject())return false;
        const auto v=item.toObject();
        for(const auto* key:{"id","x","y","w","h","rotation","font"})if(!v.value(key).isDouble())return false;
        Node n;n.id=v.value("id").toInt();
        if(version>=4){if(!v.value("group").isDouble())return false;n.group=v.value("group").toInt(-1);}
        if(version>=5){if(!v.value("locked").isBool())return false;n.locked=v.value("locked").toBool();}
        if(version>=10){if(!v.value("hidden").isBool()||!v.value("layerName").isString())return false;n.hidden=v.value("hidden").toBool();n.layerName=v.value("layerName").toString();}
        n.kind=v.value("kind").toString();n.text=v.value("text").toString();
        n.bounds={v.value("x").toDouble(),v.value("y").toDouble(),v.value("w").toDouble(),v.value("h").toDouble()};
        n.rotation=v.value("rotation").toDouble();n.font=v.value("font").toInt();
        if(version>=6){
            if(!v.value("fontFamily").isString())return false;
            for(const auto* key:{"bold","italic","underline","textShadow"})if(!v.value(key).isBool())return false;
            for(const auto* key:{"textAlign","verticalAlign","letterSpacing"})if(!v.value(key).isDouble())return false;
            n.fontFamily=v.value("fontFamily").toString();n.bold=v.value("bold").toBool();
            n.italic=v.value("italic").toBool();n.underline=v.value("underline").toBool();n.textShadow=v.value("textShadow").toBool();
            n.textAlign=v.value("textAlign").toInt(-1);n.verticalAlign=v.value("verticalAlign").toInt(-1);n.letterSpacing=v.value("letterSpacing").toInt(-1);
        }
        if(version>=9){if(!v.value("opacity").isDouble())return false;n.opacity=v.value("opacity").toInt(-1);}
        if(version>=8){
            for(const auto* key:{"gradient","shapeShadow"})if(!v.value(key).isBool())return false;
            for(const auto* key:{"gradientAngle","strokeWidth","cornerRadius","shadowOffset","strokeStyle"})if(!v.value(key).isDouble())return false;
            n.gradient=v.value("gradient").toBool();n.shapeShadow=v.value("shapeShadow").toBool();
            n.fillEnd=QColor(v.value("fillEnd").toString());n.shadowColor=QColor(v.value("shadowColor").toString());
            n.gradientAngle=v.value("gradientAngle").toInt(-1);n.strokeWidth=v.value("strokeWidth").toInt(-1);
            n.cornerRadius=v.value("cornerRadius").toInt(-1);n.shadowOffset=v.value("shadowOffset").toInt(-1);n.strokeStyle=v.value("strokeStyle").toInt(-1);
        }
        n.fill=QColor(v.value("fill").toString());n.stroke=QColor(v.value("stroke").toString());n.ink=QColor(v.value("ink").toString());
        if(n.kind=="image"){
            const auto data=v.value("png").toString().toLatin1();
            if(data.size()>24LL*1024*1024)return false;
            QByteArray decoded=QByteArray::fromBase64(data);
            QBuffer b(&decoded);b.open(QIODevice::ReadOnly);n.image=readImage(&b);
            if(n.image.isNull())return false;
            if(version>=3){
                if(!v.value("adjust").isObject()||!v.value("crop").isArray())return false;
                const auto a=v.value("adjust").toObject();
                for(const auto* key:{"brightness","contrast","saturation","opacity"})if(!a.value(key).isDouble())return false;
                for(const auto* key:{"gray","flipH","flipV"})if(!a.value(key).isBool())return false;
                n.adjustments={a.value("brightness").toInt(101),a.value("contrast").toInt(101),a.value("saturation").toInt(101),
                    a.value("opacity").toInt(-1),a.value("gray").toBool(),a.value("flipH").toBool(),a.value("flipV").toBool()};
                const auto crop=v.value("crop").toArray();if(crop.size()!=4)return false;
                for(const auto& f:crop)if(!f.isDouble())return false;
                n.crop=QRectF(crop[0].toDouble(),crop[1].toDouble(),crop[2].toDouble(),crop[3].toDouble());
            }
            total+=qint64(n.image.width())*n.image.height();if(total>16000000)return false;
        }
        d.nodes.append(std::move(n));
    }
    const auto edges=o.value("links").toArray();if(edges.size()>512)return false;
    for(const auto& value:edges){
        if(!value.isObject())return false;const auto e=value.toObject();
        if(!e.value("from").isDouble()||!e.value("to").isDouble())return false;
        const int route=version>=7?e.value("route").toInt(-1):0;
        d.links.append({e.value("from").toInt(),e.value("to").toInt(),QColor(e.value("color").toString()),route});
    }
    if(!valid(d))return false;*out=std::move(d);return true;
}
inline bool save(const Document& d,const QString& path){
    const auto bytes=encode(d);if(bytes.isEmpty())return false;
    QSaveFile file(path);file.setDirectWriteFallback(false);
    return file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size()&&file.commit();
}
inline bool load(const QString& path,Document* out){
    QFile file(path);if(!file.open(QIODevice::ReadOnly)||file.size()>96LL*1024*1024)return false;
    return decode(file.readAll(),out);
}
// Document snapshots share image buffers; cap history and retained pixels.
class History {
public:
    const Document& document()const{return current;}
    bool dirty()const{return revision!=saved;}
    void markSaved(){saved=revision;}
    bool canUndo()const{return !past.isEmpty();}
    bool canRedo()const{return !future.isEmpty();}
    void reset(Document d){current=std::move(d);past.clear();future.clear();revision=++serial;saved=revision;}
    bool apply(Document d){
        if(!valid(d))return false;
        past.append({current,revision});future.clear();current=std::move(d);revision=++serial;
        trim(past);return true;
    }
    bool undo(){if(past.isEmpty())return false;future.append({current,revision});auto s=past.takeLast();current=std::move(s.doc);revision=s.rev;trim(future);return true;}
    bool redo(){if(future.isEmpty())return false;past.append({current,revision});auto s=future.takeLast();current=std::move(s.doc);revision=s.rev;trim(past);return true;}
private:
    struct State{Document doc;quint64 rev;};
    static void trim(QVector<State>& states){
        qint64 pixels=0;int keep=0;
        QSet<qint64> images;
        for(int i=int(states.size())-1;i>=0&&keep<24;--i){
            for(const auto& n:states[i].doc.nodes)if(!n.image.isNull()&&!images.contains(n.image.cacheKey())){
                images.insert(n.image.cacheKey());pixels+=qint64(n.image.width())*n.image.height();
            }
            if(pixels>24000000)break;++keep;
        }
        if(states.size()>keep)states.remove(0,states.size()-keep);
    }
    Document current;QVector<State> past,future;quint64 serial=0,revision=0,saved=0;
};
}
