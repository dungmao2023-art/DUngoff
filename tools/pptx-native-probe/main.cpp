// SPDX-License-Identifier: MPL-2.0
// Native OOXML scene preview. No LibreOfficeKit, browser or network.
#include "model/SceneModel.h"
#include <QGuiApplication>
#include <QQuickWindow>
#include <QQuickPaintedItem>
#include <QPainter>
#include <QKeyEvent>
#include <QResizeEvent>
#include <QTimer>
#include <QDebug>
#include <QCache>
#include <QtMath>
#include <memory>
#include <cmath>

using namespace dung::pptmodel;
namespace {
constexpr qreal kWidth=1280;
class Surface final : public QQuickPaintedItem {
public:
    explicit Surface(const QColor& color,QQuickItem* parent):QQuickPaintedItem(parent),m_background(color){}
    Surface(const SceneNode& node,QImage image,qreal emuScale,QQuickItem* parent):
        QQuickPaintedItem(parent),m_node(node),m_image(std::move(image)),m_emuScale(emuScale),m_isNode(true){
        setTransformOrigin(QQuickItem::Center);
        setAntialiasing(true);
    }
    void paint(QPainter* p) override{
        p->setRenderHint(QPainter::Antialiasing);
        p->setRenderHint(QPainter::SmoothPixmapTransform);
        const QRectF rect(0,0,width(),height());
        if(!m_isNode){p->fillRect(rect,m_background);return;}
        p->save();
        p->translate(rect.center());p->scale(m_node.flipH?-1:1,m_node.flipV?-1:1);p->translate(-rect.center());
        if(!m_image.isNull())p->drawImage(rect,m_image);
        else if(m_node.kind=="pic"||m_node.kind=="grpSp"||m_node.kind=="graphicFrame"||
                m_node.kind=="cxnSp"||(m_node.geometry!="rect"&&m_node.geometry!="ellipse"&&
                m_node.geometry!="roundRect"&& !m_node.geometry.isEmpty())){
            p->setPen(QPen(QColor("#b45309"),1,Qt::DashLine));
            p->setBrush(QColor(245,158,11,28));p->drawRect(rect.adjusted(1,1,-1,-1));
            p->setFont(QFont("Sans Serif",9));
            p->drawText(rect,Qt::AlignCenter|Qt::TextWordWrap,QStringLiteral("Chưa hỗ trợ: ")+m_node.name);
        }else{
            p->setBrush(m_node.fill.isValid()?QBrush(m_node.fill):QBrush(Qt::NoBrush));
            p->setPen(m_node.stroke.isValid()?QPen(m_node.stroke,1):QPen(Qt::NoPen));
            if(m_node.geometry=="ellipse")p->drawEllipse(rect);
            else if(m_node.geometry=="roundRect")p->drawRoundedRect(rect,8,8);
            else p->drawRect(rect);
            if(!m_node.text.isEmpty()){
                QFont font(m_node.fontFamily.isEmpty()?QStringLiteral("Sans Serif"):m_node.fontFamily);
                const qreal pt=m_node.fontPt>0?m_node.fontPt:18;
                font.setPixelSize(qBound(1,qRound(pt*12700*m_emuScale),512));
                font.setBold(m_node.bold);p->setFont(font);
                p->setPen(m_node.textColor.isValid()?m_node.textColor:QColor(Qt::black));
                int flags=Qt::TextWordWrap;
                if(m_node.alignment=="ctr")flags|=Qt::AlignHCenter;
                else if(m_node.alignment=="r")flags|=Qt::AlignRight;
                else if(m_node.alignment=="just")flags|=Qt::AlignJustify;
                else flags|=Qt::AlignLeft;
                if(m_node.anchor=="ctr")flags|=Qt::AlignVCenter;
                else if(m_node.anchor=="b")flags|=Qt::AlignBottom;
                else flags|=Qt::AlignTop;
                const auto textRect=rect.adjusted(m_node.insetLeft*m_emuScale,m_node.insetTop*m_emuScale,
                    -m_node.insetRight*m_emuScale,-m_node.insetBottom*m_emuScale);
                if(!textRect.isEmpty())p->drawText(textRect,flags,m_node.text);
            }
        }
        p->restore();
    }
private:
    QColor m_background;
    SceneNode m_node;
    QImage m_image;
    qreal m_emuScale=1;
    bool m_isNode=false;
};
class Preview final : public QQuickWindow {
public:
    Preview(){
        setColor(QColor("#18202d"));resize(1280,800);
        m_page=new QQuickItem(contentItem());m_page->setClip(true);
    }
    bool open(const QString& path,int initial){
        QString error;
        if(!m_model.open(path,&error)){qCritical().noquote()<<error;return false;}
        m_media.clear();return showSlide(qBound(0,initial,m_model.slideCount()-1));
    }
    bool showSlide(int index){
        SlideScene scene;QString error;
        if(!readScene(m_model,index,&scene,&error)){qWarning().noquote()<<error;return false;}
        // Construct only after parsing succeeds, preserving the previous page
        // on failure. Each shape is an independent retained scene item.
        const auto children=m_page->childItems();
        for(auto* child:children)delete child;
        m_index=index;const qreal s=kWidth/scene.pageEmu.width();
        m_page->setSize(QSizeF(kWidth,scene.pageEmu.height()*s));
        auto* background=new Surface(scene.background,m_page);
        background->setSize(m_page->size());background->setZ(-1);
        qint64 textureBudget=96LL*1024*1024;
        int visible=0,omitted=0;
        for(const auto& node:scene.nodes){
            if(node.hidden)continue;
            if(!node.hasTransform){++omitted;continue;}
            const QRectF b(node.bounds.topLeft()*s,QSizeF(node.bounds.width()*s,node.bounds.height()*s));
            if(b.width()<=0||b.height()<=0||b.width()>16384||b.height()>16384){++omitted;continue;}
            const QSize pixels(qMax(1,qCeil(b.width())),qMax(1,qCeil(b.height())));
            const QSize tex=pixels.scaled(pixels.boundedTo(QSize(2048,2048)),Qt::KeepAspectRatio).expandedTo(QSize(1,1));
            const qint64 cost=qint64(tex.width())*tex.height()*4;
            if(cost>textureBudget){++omitted;continue;}
            textureBudget-=cost;
            QImage image;
            if(!node.mediaPart.isEmpty()){
                const QString key=node.mediaPart+":"+QString::number(tex.width())+"x"+QString::number(tex.height());
                if(const auto* cached=m_media.object(key))image=*cached;
                else{
                    image=decodeSceneImage(m_model,node.mediaPart,tex);
                    if(!image.isNull()){
                        const auto kib=qMax<qint64>(1,(image.sizeInBytes()+1023)/1024);
                        if(kib<=m_media.maxCost())m_media.insert(key,new QImage(image),qsizetype(kib));
                    }
                }
            }
            auto* item=new Surface(node,std::move(image),s,m_page);
            item->setPosition(b.topLeft());item->setSize(b.size());item->setTextureSize(tex);
            item->setRotation(node.rotation);item->setZ(visible++);
        }
        fitPage();
        setTitle(QStringLiteral("Dũng Office - Native PPTX preview | %1/%2 | %3 cảnh báo | %4 bỏ qua")
            .arg(index+1).arg(m_model.slideCount()).arg(scene.warnings.size()).arg(omitted));
        qInfo().noquote()<<title()<<scene.warnings.join("; ");
        return true;
    }
protected:
    void resizeEvent(QResizeEvent* event) override{QQuickWindow::resizeEvent(event);fitPage();}
    void keyPressEvent(QKeyEvent* event) override{
        switch(event->key()){
        case Qt::Key_Right:case Qt::Key_PageDown:
            if(m_index+1<m_model.slideCount())showSlide(m_index+1);break;
        case Qt::Key_Left:case Qt::Key_PageUp:
            if(m_index>0)showSlide(m_index-1);break;
        case Qt::Key_Home:showSlide(0);break;
        case Qt::Key_End:showSlide(m_model.slideCount()-1);break;
        case Qt::Key_Escape:close();break;
        default:QQuickWindow::keyPressEvent(event);return;
        }
        event->accept();
    }
private:
    void fitPage(){
        if(!m_page||m_page->width()<=0||m_page->height()<=0)return;
        const qreal scale=qMax(qreal(.001),qMin((width()-24.)/m_page->width(),(height()-24.)/m_page->height()));
        m_page->setTransformOrigin(QQuickItem::TopLeft);m_page->setScale(scale);
        m_page->setPosition(QPointF((width()-m_page->width()*scale)/2,(height()-m_page->height()*scale)/2));
    }
    PresentationModel m_model;
    QCache<QString,QImage> m_media{32*1024};
    QQuickItem* m_page=nullptr;
    int m_index=0;
};
}
int main(int argc,char** argv){
    QGuiApplication app(argc,argv);
    const auto args=app.arguments();
    if(args.size()<2){qCritical()<<"Usage: dung-pptnativeprobe file.pptx [zero-based slide]";return 2;}
    bool ok=false;const int index=args.value(2).toInt(&ok);
    Preview window;
    if(!window.open(args[1],ok?index:0))return 1;
    window.show();return app.exec();
}
