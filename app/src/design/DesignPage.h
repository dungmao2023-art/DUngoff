// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "DesignDocument.h"
#include "DesignTemplates.h"
#include "DiagramLayout.h"
#include <QApplication>
#include <QClipboard>
#include <QMimeData>
#include <QScreen>
#include <QTextOption>
#include <QWidget>
#include <QGraphicsView>
#include <QGraphicsScene>
#include <QGraphicsItem>
#include <QGraphicsPathItem>
#include <QGraphicsSceneMouseEvent>
#include <QPdfWriter>
#include <QPageSize>
#include <QPageLayout>
#include <QHash>
#include <QTransform>
#include <QLineF>
#include <algorithm>
#include <limits>
#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QScrollArea>
#include <QPushButton>
#include <QLabel>
#include <QLineEdit>
#include <QInputDialog>
#include <QListWidget>
#include <QTextEdit>
#include <QFontComboBox>
#include <QComboBox>
#include <QFont>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QColorDialog>
#include <QFileDialog>
#include <QMessageBox>
#include <QInputDialog>
#include <QDialog>
#include <QGridLayout>
#include <QIcon>
#include <QCache>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QTimer>
#include <QShortcut>
#include <QSignalBlocker>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QFileInfo>
#include <functional>

namespace dung::design {
inline QImage adjustedPicture(const Node& n){
    if(n.image.isNull())return {};
    if(n.adjustments.neutral()&&n.crop==QRectF(0,0,1,1))return n.image;
    // Source image cacheKey changes on writes; all nondestructive parameters
    // participate in the cache identity. Budget in KiB, not image count.
    static QCache<QString,QImage> cache(32*1024);
    const auto key=QString::number(n.image.cacheKey())+":"+n.adjustments.key()+":"+
        QString::number(n.crop.x(),'g',16)+":"+QString::number(n.crop.y(),'g',16)+":"+
        QString::number(n.crop.width(),'g',16)+":"+QString::number(n.crop.height(),'g',16);
    if(const auto* hit=cache.object(key))return *hit;
    const QRectF r(n.crop.x()*n.image.width(),n.crop.y()*n.image.height(),n.crop.width()*n.image.width(),n.crop.height()*n.image.height());
    auto result=dung::graphics::adjustImage(n.image.copy(r.toAlignedRect().intersected(n.image.rect())),n.adjustments);
    if(!result.isNull()){
        const auto cost=qMax<qint64>(1,(result.sizeInBytes()+1023)/1024);
        if(cost<=cache.maxCost())cache.insert(key,new QImage(result),qsizetype(cost));
    }
    return result;
}
inline void paintNodeContent(QPainter* p,const Node& n){
    const QRectF r(0,0,n.bounds.width(),n.bounds.height());
    p->setRenderHint(QPainter::Antialiasing);
    p->setRenderHint(QPainter::SmoothPixmapTransform);
    if(n.kind=="image"){p->drawImage(r,adjustedPicture(n));return;}
    if(n.kind!="text"){
        QPainterPath shape;
        if(n.kind=="ellipse")shape.addEllipse(r);
        else if(n.kind=="diamond"){
            shape.moveTo(r.center().x(),0);shape.lineTo(r.right(),r.center().y());
            shape.lineTo(r.center().x(),r.bottom());shape.lineTo(0,r.center().y());shape.closeSubpath();
        }else if(n.kind=="arrow"){
            const qreal h=r.height(),w=r.width();
            shape.moveTo(0,h*.42);shape.lineTo(w*.78,h*.42);shape.lineTo(w*.78,h*.15);
            shape.lineTo(w,h*.5);shape.lineTo(w*.78,h*.85);shape.lineTo(w*.78,h*.58);shape.lineTo(0,h*.58);shape.closeSubpath();
        }else {const qreal radius=qMin(qreal(n.cornerRadius),qMin(r.width(),r.height())/2);shape.addRoundedRect(r,radius,radius);}
        if(n.shapeShadow){p->save();p->translate(n.shadowOffset,n.shadowOffset);p->setPen(Qt::NoPen);p->setBrush(n.shadowColor);p->drawPath(shape);p->restore();}
        QBrush brush(n.kind=="arrow"?n.stroke:n.fill);
        if(n.gradient){
            const qreal angle=qDegreesToRadians(qreal(n.gradientAngle));
            const QPointF axis(qCos(angle),qSin(angle));
            const qreal span=(qAbs(axis.x())*r.width()+qAbs(axis.y())*r.height())/2;
            QLinearGradient gradient(r.center()-axis*span,r.center()+axis*span);
            gradient.setColorAt(0,n.fill);gradient.setColorAt(1,n.fillEnd);brush=QBrush(gradient);
        }
        if(n.strokeWidth==0||n.kind=="arrow")p->setPen(Qt::NoPen);
        else {QPen pen(n.stroke,n.strokeWidth,n.strokeStyle==1?Qt::DashLine:n.strokeStyle==2?Qt::DotLine:Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin);p->setPen(pen);}
        p->setBrush(brush);p->drawPath(shape);
        if(n.kind=="arrow")return;
    }
    if(n.text.isEmpty())return;
    QFont f=p->font();if(!n.fontFamily.isEmpty())f.setFamily(n.fontFamily);
    f.setPixelSize(n.font);f.setBold(n.bold);f.setItalic(n.italic);f.setUnderline(n.underline);
    f.setLetterSpacing(QFont::AbsoluteSpacing,n.letterSpacing);p->setFont(f);
    const int flags=(n.textAlign==0?Qt::AlignLeft:n.textAlign==2?Qt::AlignRight:Qt::AlignHCenter)|
        (n.verticalAlign==0?Qt::AlignTop:n.verticalAlign==2?Qt::AlignBottom:Qt::AlignVCenter)|Qt::TextWordWrap;
    const QRectF area=r.adjusted(10,6,-10,-6);
    if(area.isEmpty())return;
    p->save();p->setClipRect(r,Qt::IntersectClip);
    if(n.textShadow){p->setPen(QColor(0,0,0,110));const qreal offset=qMax(qreal(1),n.font/16.);p->drawText(area.translated(offset,offset),flags,n.text);}
    p->setPen(n.ink);p->drawText(area,flags,n.text);p->restore();
}
inline void paintNode(QPainter* p,const Node& n){
    if(n.hidden)return;
    p->save();p->setOpacity(p->opacity()*n.opacity/100.);paintNodeContent(p,n);p->restore();
}
// Return the intersection with the rotated rectangular node boundary.
inline QPointF linkAnchor(const Node& n,const QPointF& target){
    const auto center=n.bounds.center();QTransform t;t.translate(center.x(),center.y());t.rotate(n.rotation);
    const QPointF local=t.inverted().map(target);
    const qreal hw=n.bounds.width()/2,hh=n.bounds.height()/2;
    const qreal dx=local.x()/hw,dy=local.y()/hh;
    const qreal scale=n.kind=="ellipse"?std::hypot(dx,dy):n.kind=="diamond"?qAbs(dx)+qAbs(dy):qMax(qAbs(dx),qAbs(dy));
    if(scale<1e-9)return center;
    return t.map(local/scale);
}
inline QPainterPath linkPath(const Node& from,const Node& to,int route=0){
    const auto ac=from.bounds.center(),bc=to.bounds.center();
    const bool horizontal=qAbs(bc.x()-ac.x())>=qAbs(bc.y()-ac.y());
    const qreal direction=horizontal?(bc.x()>=ac.x()?1:-1):(bc.y()>=ac.y()?1:-1);
    const QPointF axis=horizontal?QPointF(direction,0):QPointF(0,direction);
    const QPointF a=linkAnchor(from,route?ac+axis*100:bc),b=linkAnchor(to,route?bc-axis*100:ac);
    QPainterPath p(a);
    if(QLineF(a,b).length()<1)return p;
    QPointF tail=a;
    if(route){
        const qreal middle=horizontal?(a.x()+b.x())/2:(a.y()+b.y())/2;
        const QPointF c=horizontal?QPointF(middle,a.y()):QPointF(a.x(),middle);
        const QPointF d=horizontal?QPointF(middle,b.y()):QPointF(b.x(),middle);
        if(route==1){p.lineTo(c);p.lineTo(d);p.lineTo(b);}
        else p.cubicTo(c,d,b);
        if(QLineF(d,b).length()>0.01)tail=d;else if(QLineF(c,b).length()>0.01)tail=c;
    }else p.lineTo(b);
    const QLineF line(tail,b);if(line.length()<.01)return p;
    const QPointF unit=(b-tail)/line.length(),normal(-unit.y(),unit.x());
    const qreal size=qMin(qreal(14),line.length()/3);
    p.moveTo(b-unit*size+normal*size*.5);p.lineTo(b);p.lineTo(b-unit*size-normal*size*.5);
    return p;
}
struct RouteObstacle {int id;QRectF rect;};
inline RouteObstacle routeObstacle(const Node& n){
    QTransform t;t.translate(n.bounds.center().x(),n.bounds.center().y());t.rotate(n.rotation);
    const QRectF box(-n.bounds.width()/2,-n.bounds.height()/2,n.bounds.width(),n.bounds.height());
    const qreal padding=12+n.strokeWidth/2.;
    return {n.id,t.mapRect(box).adjusted(-padding,-padding,padding,padding)};
}
inline QPainterPath routedLink(const Node& from,const Node& to,int route,const QVector<RouteObstacle>& obstacles,const QRectF& page){
    if(route!=1)return linkPath(from,to,route);
    const auto ac=from.bounds.center(),bc=to.bounds.center();
    const bool horizontal=qAbs(bc.x()-ac.x())>=qAbs(bc.y()-ac.y());
    const QPointF axis=horizontal?QPointF(bc.x()>=ac.x()?1:-1,0):QPointF(0,bc.y()>=ac.y()?1:-1);
    const auto a=linkAnchor(from,ac+axis*100),b=linkAnchor(to,bc-axis*100);
    const qreal middle=horizontal?(a.x()+b.x())/2:(a.y()+b.y())/2;
    const QVector<QPointF> ordinary{a,horizontal?QPointF(middle,a.y()):QPointF(a.x(),middle),horizontal?QPointF(middle,b.y()):QPointF(b.x(),middle),b};
    auto clear=[&](const QVector<QPointF>& points){
        for(int i=1;i<points.size();++i){
            const auto x=points[i-1],y=points[i];if(QLineF(x,y).length()<.01)continue;
            for(const auto& ob:obstacles){
                if(ob.id==from.id||ob.id==to.id)continue;
                const auto& r=ob.rect;
                if(qAbs(x.x()-y.x())<.01){
                    if(x.x()>r.left()&&x.x()<r.right()&&qMax(x.y(),y.y())>r.top()&&qMin(x.y(),y.y())<r.bottom())return false;
                }else if(qAbs(x.y()-y.y())<.01){
                    if(x.y()>r.top()&&x.y()<r.bottom()&&qMax(x.x(),y.x())>r.left()&&qMin(x.x(),y.x())<r.right())return false;
                }else return false;
            }
        }
        return true;
    };
    if(clear(ordinary))return linkPath(from,to,route);
    // Try four outside corridors and choose the shortest collision-free path.
    // Bounded work: four candidates, three orthogonal segments each.
    QRectF envelope=routeObstacle(from).rect.united(routeObstacle(to).rect);
    const auto region=envelope.adjusted(-24,-24,24,24);
    for(const auto& ob:obstacles)if(ob.rect.intersects(region))envelope=envelope.united(ob.rect);
    QVector<QPointF> best;double bestLength=std::numeric_limits<double>::infinity();
    auto consider=[&](bool vertical,qreal corridor){
        const QPointF p=vertical?linkAnchor(from,QPointF(corridor,ac.y())):linkAnchor(from,QPointF(ac.x(),corridor));
        const QPointF q=vertical?linkAnchor(to,QPointF(corridor,bc.y())):linkAnchor(to,QPointF(bc.x(),corridor));
        QVector<QPointF> points{p,vertical?QPointF(corridor,p.y()):QPointF(p.x(),corridor),vertical?QPointF(corridor,q.y()):QPointF(q.x(),corridor),q};
        if(!clear(points))return;double length=0;
        for(int i=0;i<points.size();++i){if(!page.contains(points[i]))return;if(i)length+=QLineF(points[i-1],points[i]).length();}
        if(length<bestLength){bestLength=length;best=std::move(points);}
    };
    consider(true,envelope.left()-4);consider(true,envelope.right()+4);
    consider(false,envelope.top()-4);consider(false,envelope.bottom()+4);
    if(best.isEmpty())return linkPath(from,to,route); // overlapping or dense layouts
    QPainterPath path(best.first());QPointF tail=best.first();
    for(int i=1;i<best.size();++i)if(QLineF(best[i-1],best[i]).length()>.01){tail=best[i-1];path.lineTo(best[i]);}
    const auto end=best.last();const QLineF last(tail,end);
    if(last.length()>.01){const QPointF unit=(end-tail)/last.length(),normal(-unit.y(),unit.x());const qreal size=qMin(qreal(14),last.length()/3);
        path.moveTo(end-unit*size+normal*size*.5);path.lineTo(end);path.lineTo(end-unit*size-normal*size*.5);}
    return path;
}
inline void paintDocument(QPainter& p,const Document& d){
    p.fillRect(QRectF(QPointF(0,0),QSizeF(d.page)),d.background);
    p.setClipRect(QRectF(QPointF(0,0),QSizeF(d.page)));
    QVector<RouteObstacle> obstacles;for(const auto& n:d.nodes)if(!n.hidden)obstacles.append(routeObstacle(n));
    for(const auto& e:d.links){
        const Node* a=nullptr;const Node* b=nullptr;
        for(const auto& n:d.nodes){if(n.id==e.from)a=&n;if(n.id==e.to)b=&n;}
        if(a&&b&&!a->hidden&&!b->hidden){p.setRenderHint(QPainter::Antialiasing);p.setPen(QPen(e.color,3,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.setBrush(Qt::NoBrush);p.drawPath(routedLink(*a,*b,e.route,obstacles,QRectF(QPointF(0,0),QSizeF(d.page))));}
    }
    for(const auto& n:d.nodes){
        p.save();p.translate(n.bounds.topLeft());p.translate(n.bounds.width()/2,n.bounds.height()/2);
        p.rotate(n.rotation);p.translate(-n.bounds.width()/2,-n.bounds.height()/2);paintNode(&p,n);p.restore();
    }
    p.setClipping(false);
}
inline QImage renderDocument(const Document& d,QSize target={}){
    if(!valid(d))return {};
    if(target.isEmpty())target=d.page;
    if(target.width()>4096||target.height()>4096)return {};
    QImage image(target,QImage::Format_ARGB32_Premultiplied);if(image.isNull())return {};
    image.fill(Qt::transparent);
    QPainter p(&image);p.scale(qreal(target.width())/d.page.width(),qreal(target.height())/d.page.height());
    paintDocument(p,d);p.end();return image;
}
inline bool writePdf(const Document& d,const QString& path){
    if(!valid(d))return false;
    QSaveFile file(path);file.setDirectWriteFallback(false);
    if(!file.open(QIODevice::WriteOnly))return false;
    {
        QPdfWriter pdf(&file);pdf.setResolution(96);
        const QPageSize size(QSizeF(d.page.width()*25.4/96.,d.page.height()*25.4/96.),QPageSize::Millimeter,QStringLiteral("Design"),QPageSize::ExactMatch);
        if(!pdf.setPageLayout(QPageLayout(size,QPageLayout::Portrait,QMarginsF(0,0,0,0))))return false;
        QPainter p;if(!p.begin(&pdf))return false;
        p.scale(qreal(pdf.width())/d.page.width(),qreal(pdf.height())/d.page.height());
        paintDocument(p,d);if(!p.end())return false;
    }
    return file.commit();
}
class Item final:public QGraphicsItem {
public:
    explicit Item(Node n):node(std::move(n)){
        setFlags(node.locked?GraphicsItemFlags(ItemSendsGeometryChanges):GraphicsItemFlags(ItemIsSelectable|ItemIsMovable|ItemSendsGeometryChanges));
        if(node.locked||node.hidden)setAcceptedMouseButtons(Qt::NoButton);
        setVisible(!node.hidden);
        setPos(node.bounds.topLeft());setTransformOriginPoint(QPointF(node.bounds.width()/2,node.bounds.height()/2));setRotation(node.rotation);
    }
    QRectF boundingRect()const override{
        const qreal pad=qMax(qreal(2),node.strokeWidth/2.+1);
        const qreal shadow=node.shapeShadow?node.shadowOffset:0;
        return QRectF(0,0,node.bounds.width(),node.bounds.height()).adjusted(-pad,-pad,pad+shadow,pad+shadow);
    }
    QPainterPath shape()const override{QPainterPath path;path.addRect(QRectF(0,0,node.bounds.width(),node.bounds.height()));return path;}
    void paint(QPainter* p,const QStyleOptionGraphicsItem*,QWidget*)override{
        paintNode(p,node);
        if(isSelected()){
            QPen pen(QColor("#2563EB"),1,Qt::DashLine);pen.setCosmetic(true);p->setPen(pen);p->setBrush(Qt::NoBrush);
            p->drawRect(boundingRect());
            p->setPen(QPen(QColor("#2563EB"),1));p->setBrush(Qt::white);p->drawRect(resizeHandle());
        }
    }
    QRectF resizeHandle()const{
        const qreal side=qMin(qreal(16),qMin(node.bounds.width(),node.bounds.height())/2);
        return QRectF(node.bounds.width()-side,node.bounds.height()-side,side,side);
    }
    Node node;
    std::function<void()> moved;
    std::function<void(Item*)> snapMoved;
protected:
    void mousePressEvent(QGraphicsSceneMouseEvent* e)override{
        if(e->button()==Qt::LeftButton&&isSelected()&&scene()->selectedItems().size()==1&&resizeHandle().contains(e->pos())){
            resizing=true;initialSize=node.bounds.size();initialMouse=e->scenePos();fixedCorner=mapToScene(QPointF(0,0));
            e->accept();return;
        }
        QGraphicsItem::mousePressEvent(e);
    }
    void mouseMoveEvent(QGraphicsSceneMouseEvent* e)override{
        if(!resizing){QGraphicsItem::mouseMoveEvent(e);if(snapMoved&&e->buttons().testFlag(Qt::LeftButton))snapMoved(this);return;}
        QTransform rot;rot.rotate(node.rotation);
        const auto delta=rot.inverted().map(e->scenePos()-initialMouse);
        qreal width=qBound(qreal(12),initialSize.width()+delta.x(),qreal(32768));
        qreal height=qBound(qreal(12),initialSize.height()+delta.y(),qreal(32768));
        if(node.kind=="image"||e->modifiers().testFlag(Qt::ShiftModifier)){
            const qreal maxFactor=qMin(32768./initialSize.width(),32768./initialSize.height());
            const qreal minFactor=qMin(maxFactor,qMax(4./initialSize.width(),4./initialSize.height()));
            const qreal fx=width/initialSize.width(),fy=height/initialSize.height();
            const qreal factor=qBound(minFactor,qAbs(fx-1)>qAbs(fy-1)?fx:fy,maxFactor);
            width=initialSize.width()*factor;height=initialSize.height()*factor;
        }
        prepareGeometryChange();node.bounds.setSize(QSizeF(width,height));
        const QPointF center(width/2,height/2);setTransformOriginPoint(center);
        setPos(fixedCorner-center+rot.map(center));
        update();if(moved)moved();e->accept();
    }
    void mouseReleaseEvent(QGraphicsSceneMouseEvent* e)override{
        if(resizing){resizing=false;e->accept();return;}
        QGraphicsItem::mouseReleaseEvent(e);
    }
private:
    bool resizing=false;QSizeF initialSize;QPointF initialMouse,fixedCorner;
protected:
    QVariant itemChange(GraphicsItemChange change,const QVariant& value)override{
        const auto result=QGraphicsItem::itemChange(change,value);
        if(change==ItemPositionHasChanged&&moved)moved();return result;
    }
};
class Canvas final:public QGraphicsView {
public:
    using QGraphicsView::QGraphicsView;
    std::function<void()> committed;
    std::function<void()> expandGroups;
    std::function<void(int)> editText;
    QVector<QLineF> guides;
    void clearGuides(){if(!guides.isEmpty()){guides.clear();viewport()->update();}}
    void drawForeground(QPainter* p,const QRectF&)override{
        QPen pen(QColor("#DB2777"),1,Qt::DashLine);pen.setCosmetic(true);p->setPen(pen);
        for(const auto& line:guides)p->drawLine(line);
    }
    void fitPage(){if(scene()&&!scene()->sceneRect().isEmpty())fitInView(scene()->sceneRect().adjusted(-24,-24,24,24),Qt::KeepAspectRatio);}
protected:
    void mousePressEvent(QMouseEvent* e)override{
        auto* clicked=dynamic_cast<Item*>(itemAt(e->pos()));
        const int group=clicked&&!clicked->node.locked?clicked->node.group:0;
        const bool wasSelected=clicked&&clicked->isSelected();
        QGraphicsView::mousePressEvent(e);
        if(e->button()==Qt::LeftButton&&group&&scene()){
            const bool deselect=wasSelected&&e->modifiers().testFlag(Qt::ControlModifier)&&!clicked->isSelected();
            for(auto* raw:scene()->items())if(auto* item=dynamic_cast<Item*>(raw);item&&item->node.group==group)item->setSelected(!deselect);
        }
    }
    void mouseDoubleClickEvent(QMouseEvent* e)override{
        auto* item=dynamic_cast<Item*>(itemAt(e->pos()));
        if(e->button()==Qt::LeftButton&&item&&!item->node.locked&&!item->node.group&&item->node.kind!="image"&&item->node.kind!="arrow"&&editText){
            const int id=item->node.id;clearGuides();e->accept();editText(id);return;
        }
        QGraphicsView::mouseDoubleClickEvent(e);
    }
    void mouseReleaseEvent(QMouseEvent* e)override{
        QGraphicsView::mouseReleaseEvent(e);clearGuides();if(expandGroups)expandGroups();if(committed)committed();
    }
    void resizeEvent(QResizeEvent* e)override{QGraphicsView::resizeEvent(e);fitPage();}
};

class DesignPage final:public QWidget {
public:
    explicit DesignPage(QWidget* parent=nullptr):QWidget(parent){
        setObjectName("DungDesignPage");
        auto* root=new QVBoxLayout(this);root->setContentsMargins(12,10,12,10);root->setSpacing(8);
        auto* heading=new QHBoxLayout;
        title=new QLabel(this);title->setStyleSheet("font-size:19px;font-weight:700;color:#24344C;");
        status=new QLabel(this);status->setTextFormat(Qt::PlainText);
        heading->addWidget(title);heading->addStretch();heading->addWidget(status);root->addLayout(heading);
        auto* bar=new QHBoxLayout;bar->setSpacing(4);
        auto* viewBar=new QHBoxLayout;viewBar->setSpacing(4);
        auto button=[this](QBoxLayout* row,const QString& label,std::function<void()> fn){
            auto* b=new QPushButton(label,this);b->setMinimumHeight(30);row->addWidget(b);
            connect(b,&QPushButton::clicked,this,[fn=std::move(fn)]{fn();});return b;
        };
        button(bar,tr("Mới"),[this]{newDocument(history.document().diagram);});
        button(bar,tr("Mẫu"),[this]{chooseTemplate();});
        button(bar,tr("Mở"),[this]{const auto p=QFileDialog::getOpenFileName(this,tr("Mở thiết kế"),{},tr("Basic Design (*.dungdesign)"));if(!p.isEmpty())openFile(p);});
        button(bar,tr("Lưu"),[this]{saveFile();});
        button(bar,tr("Xuất PNG"),[this]{exportPng();});
        auto* send=button(bar,tr("Sang Office"),[this]{if(officeImageTarget)officeImageTarget(renderForOffice());});send->setObjectName("DesignSendOffice");send->setToolTip(tr("Chèn thiết kế hiện tại dưới dạng ảnh vào tài liệu Office đang mở"));send->setEnabled(false);
        button(bar,tr("Xuất PDF"),[this]{exportPdf();});
        undoButton=button(viewBar,tr("↶"),[this]{undo();});undoButton->setToolTip(tr("Hoàn tác"));
        redoButton=button(viewBar,tr("↷"),[this]{redo();});redoButton->setToolTip(tr("Làm lại"));
        snapCheck=new QCheckBox(tr("Căn thông minh"),this);snapCheck->setChecked(true);viewBar->addWidget(snapCheck);
        auto* showInsert=new QPushButton(tr("Đối tượng"),this);
        showInsert->setObjectName(QStringLiteral("DesignToggleInsert"));showInsert->setCheckable(true);showInsert->setChecked(true);
        showInsert->setToolTip(tr("Hiện hoặc thu gọn bảng thêm đối tượng"));
        auto* showInspector=new QPushButton(tr("Thuộc tính"),this);
        showInspector->setObjectName(QStringLiteral("DesignToggleInspector"));showInspector->setCheckable(true);showInspector->setChecked(true);
        showInspector->setToolTip(tr("Hiện hoặc thu gọn bảng thuộc tính và layer"));
        bar->addStretch();root->addLayout(bar);
        viewBar->addStretch();viewBar->addWidget(showInsert);viewBar->addWidget(showInspector);
        button(viewBar,tr("Vừa khít"),[this]{view->fitPage();});root->addLayout(viewBar);
        auto* body=new QHBoxLayout;body->setSpacing(8);root->addLayout(body,1);
        auto* insert=new QVBoxLayout;insert->addWidget(new QLabel(tr("THÊM ĐỐI TƯỢNG"),this));
        button(insert,tr("Văn bản"),[this]{add("text");});
        button(insert,tr("Hình chữ nhật"),[this]{add("rect");});
        button(insert,tr("Hình tròn"),[this]{add("ellipse");});
        button(insert,tr("Hình thoi"),[this]{add("diamond");});
        button(insert,tr("Mũi tên"),[this]{add("arrow");});
        button(insert,tr("Hình ảnh"),[this]{insertImage();});
        auto* pasteImage=button(insert,tr("Dán ảnh"),[this]{if(!pasteClipboardImage())QMessageBox::information(this,tr("Dán ảnh"),tr("Clipboard chưa có ảnh hợp lệ hoặc thiết kế đã đạt giới hạn."));});pasteImage->setObjectName("DesignPasteImage");
        linkButton=button(insert,tr("Nối hai khối"),[this]{connectSelected();});
        unlinkButton=button(insert,tr("Bỏ đường nối"),[this]{disconnectSelected();});
        routeStyle=new QComboBox(this);routeStyle->addItems({tr("Nối thẳng"),tr("Gấp khúc"),tr("Đường cong")});routeStyle->setCurrentIndex(1);insert->addWidget(routeStyle);
        routeButton=button(insert,tr("Đổi kiểu đường nối"),[this]{changeLinkRoute();});
        autoLayoutBtn=button(insert,tr("Tự bố trí sơ đồ"),[this]{autoLayout();});
        linkButton->setToolTip(tr("Chọn hai khối bằng Ctrl; nối theo thứ tự trái sang phải, hoặc trên xuống dưới."));
        insert->addSpacing(10);
        button(insert,tr("Màu nền"),[this]{
            auto d=history.document();const auto color=QColorDialog::getColor(d.background,this,tr("Màu nền"));
            if(color.isValid()){d.background=color;apply(std::move(d));}
        });
        button(insert,tr("Khổ thiết kế"),[this]{changePage();});insert->addStretch();
        auto* left=new QWidget(this);left->setLayout(insert);
        auto* insertScroll=new QScrollArea(this);
        insertScroll->setObjectName(QStringLiteral("DesignInsertPanel"));
        insertScroll->setWidgetResizable(true);insertScroll->setFrameShape(QFrame::NoFrame);
        insertScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        insertScroll->setFixedWidth(176);insertScroll->setWidget(left);body->addWidget(insertScroll);
        scene=new QGraphicsScene(this);view=new Canvas(scene,this);view->setBackgroundBrush(QColor("#DCE2EB"));
        view->setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
        view->setDragMode(QGraphicsView::RubberBandDrag);view->setViewportUpdateMode(QGraphicsView::MinimalViewportUpdate);
        view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        view->committed=[this]{commitMovement();};
        view->expandGroups=[this]{expandGroupSelection();};
        view->editText=[this](int id){editCanvasText(id);};body->addWidget(view,1);
        auto* inspector=new QWidget(this);inspector->setMinimumWidth(190);inspector->setMaximumWidth(235);
        auto* panel=new QVBoxLayout(inspector);panel->setContentsMargins(5,0,5,0);
        selection=new QLabel(tr("Chọn đối tượng"),inspector);selection->setWordWrap(true);panel->addWidget(selection);
        properties=new QWidget(inspector);auto* form=new QFormLayout(properties);form->setContentsMargins(0,0,0,0);
        text=new QTextEdit(properties);text->setMaximumHeight(80);text->setAcceptRichText(false);form->addRow(tr("Nội dung"),text);
        font=new QSpinBox(properties);font->setRange(6,256);form->addRow(tr("Cỡ chữ"),font);
        typography=new QWidget(properties);auto* tf=new QFormLayout(typography);tf->setContentsMargins(0,0,0,0);
        family=new QFontComboBox(typography);family->setObjectName("DesignFontFamily");tf->addRow(tr("Font"),family);
        auto* styles=new QWidget(typography);auto* styleRow=new QHBoxLayout(styles);styleRow->setContentsMargins(0,0,0,0);styleRow->setSpacing(3);
        auto toggle=[&](const QString& label,const QString& tooltip){auto* b=new QPushButton(label,styles);b->setCheckable(true);b->setToolTip(tooltip);b->setMinimumWidth(28);styleRow->addWidget(b);return b;};
        boldBtn=toggle("B",tr("In đậm"));italicBtn=toggle("I",tr("In nghiêng"));underlineBtn=toggle("U",tr("Gạch chân"));
        boldBtn->setStyleSheet("font-weight:700");italicBtn->setStyleSheet("font-style:italic");underlineBtn->setStyleSheet("text-decoration:underline");
        tf->addRow(styles);
        horizontalAlign=new QComboBox(typography);horizontalAlign->addItems({tr("Trái"),tr("Giữa"),tr("Phải")});tf->addRow(tr("Căn ngang"),horizontalAlign);
        verticalAlign=new QComboBox(typography);verticalAlign->addItems({tr("Trên"),tr("Giữa"),tr("Dưới")});tf->addRow(tr("Căn dọc"),verticalAlign);
        letterSpacing=new QSpinBox(typography);letterSpacing->setRange(0,20);letterSpacing->setSuffix(" px");tf->addRow(tr("Giãn chữ"),letterSpacing);
        shadowCheck=new QCheckBox(tr("Đổ bóng chữ"),typography);tf->addRow(shadowCheck);
        form->addRow(typography);
        auto spin=[&](const QString& label,qreal min,qreal max){
            auto* s=new QDoubleSpinBox(properties);s->setRange(min,max);s->setDecimals(1);form->addRow(label,s);return s;
        };
        x=spin("X",-32768,32768);y=spin("Y",-32768,32768);w=spin(tr("Rộng"),4,32768);h=spin(tr("Cao"),4,32768);
        objectOpacity=new QSpinBox(properties);objectOpacity->setObjectName("DesignObjectOpacity");objectOpacity->setRange(0,100);objectOpacity->setSuffix("%");form->addRow(tr("Độ đậm"),objectOpacity);
        rotation=spin(tr("Xoay"),-360,360);rotation->setSuffix(QString::fromUtf8("°"));
        panel->addWidget(properties);editTools=new QWidget(inspector);auto* edit=new QVBoxLayout(editTools);edit->setContentsMargins(0,0,0,0);
        button(edit,tr("Áp dụng thuộc tính"),[this]{applyProperties();});
        imageEdit=button(edit,tr("Chỉnh ảnh…"),[this]{editPicture();});
        fillEdit=button(edit,tr("Màu hình"),[this]{changeColor(0);});strokeEdit=button(edit,tr("Màu viền"),[this]{changeColor(1);});
        shapeEdit=button(edit,tr("Hiệu ứng hình…"),[this]{editShape();});
        inkEdit=button(edit,tr("Màu chữ"),[this]{changeColor(2);});button(edit,tr("Lên trên"),[this]{layer(true);});button(edit,tr("Xuống dưới"),[this]{layer(false);});
        button(edit,tr("Nhân bản"),[this]{duplicate();});button(edit,tr("Xóa đối tượng"),[this]{removeSelected();});
        panel->addWidget(editTools);
        multiTools=new QWidget(inspector);auto* multi=new QVBoxLayout(multiTools);multi->setContentsMargins(0,0,0,0);
        alignLeft=button(multi,tr("Căn trái"),[this]{alignSelected(false,false);});
        alignTop=button(multi,tr("Căn trên"),[this]{alignSelected(true,false);});
        alignH=button(multi,tr("Căn giữa ngang"),[this]{alignSelected(false,true);});
        alignV=button(multi,tr("Căn giữa dọc"),[this]{alignSelected(true,true);});
        distributeH=button(multi,tr("Phân bố đều ngang"),[this]{distributeSelected(false);});
        distributeV=button(multi,tr("Phân bố đều dọc"),[this]{distributeSelected(true);});
        groupBtn=button(multi,tr("Nhóm đối tượng"),[this]{groupSelected();});
        ungroupBtn=button(multi,tr("Bỏ nhóm"),[this]{ungroupSelected();});
        button(multi,tr("Xóa các đối tượng"),[this]{removeSelected();});
        panel->addWidget(multiTools);
        panel->addWidget(new QLabel(tr("LAYER · TRÊN XUỐNG DƯỚI"),inspector));
        layerSearch=new QLineEdit(inspector);layerSearch->setObjectName("DesignLayerSearch");layerSearch->setPlaceholderText(tr("Tìm layer…"));panel->addWidget(layerSearch);
        layers=new QListWidget(inspector);layers->setObjectName("DesignLayers");layers->setMinimumHeight(100);layers->setMaximumHeight(180);
        layers->setSelectionMode(QAbstractItemView::SingleSelection);panel->addWidget(layers);
        auto* layerTools=new QHBoxLayout;lockBtn=button(layerTools,tr("Khóa"),[this]{toggleLayerLock();});
        visibilityBtn=button(layerTools,tr("Ẩn"),[this]{toggleLayerVisibility();});panel->addLayout(layerTools);
        auto* layerOrder=new QHBoxLayout;renameBtn=button(layerOrder,tr("Đổi tên"),[this]{renameLayer();});
        frontBtn=button(layerOrder,tr("Lên đầu"),[this]{moveLayerExtreme(true);});backBtn=button(layerOrder,tr("Xuống cuối"),[this]{moveLayerExtreme(false);});panel->addLayout(layerOrder);panel->addStretch();
        connect(layerSearch,&QLineEdit::textChanged,this,[this]{filterLayers();});
        connect(layers,&QListWidget::currentItemChanged,this,[this](QListWidgetItem* row,QListWidgetItem*){
            if(rebuilding)return;
            rebuilding=true;scene->clearSelection();
            if(row){if(auto* i=items.value(row->data(Qt::UserRole).toInt());i&&!i->node.locked&&!i->node.hidden){i->setSelected(true);expandGroupSelection();}}
            rebuilding=false;refreshInspector();updateLockButton();
        });
        auto* scroll=new QScrollArea(this);scroll->setObjectName(QStringLiteral("DesignInspectorPanel"));scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);scroll->setWidget(inspector);scroll->setFixedWidth(240);body->addWidget(scroll);
        connect(showInsert,&QPushButton::toggled,insertScroll,&QWidget::setVisible);
        connect(showInspector,&QPushButton::toggled,scroll,&QWidget::setVisible);
        // Retain the canvas and document state; toggling side panels never
        // rebuilds the scene, changes selection, or commits a model revision.
        auto refit=[this](bool){QTimer::singleShot(0,this,[this]{view->fitPage();});};
        connect(showInsert,&QPushButton::toggled,this,refit);
        connect(showInspector,&QPushButton::toggled,this,refit);
        connect(scene,&QGraphicsScene::selectionChanged,this,[this]{if(!rebuilding)refreshInspector();});
        auto shortcut=[this](const QKeySequence& key,std::function<void()> fn){auto* s=new QShortcut(key,this);s->setContext(Qt::WidgetWithChildrenShortcut);connect(s,&QShortcut::activated,this,[fn=std::move(fn)]{fn();});};
        // The main window routes Ctrl+S to the currently visible workspace.
        // Don't steal text editor Undo or Delete while typing into the inspector.
        shortcut(QKeySequence::Undo,[this]{if(view->hasFocus())undo();else if(text->hasFocus())text->undo();});
        shortcut(QKeySequence::Redo,[this]{if(view->hasFocus())redo();else if(text->hasFocus())text->redo();});
        auto* pasteShortcut=new QShortcut(QKeySequence::Paste,view);pasteShortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(pasteShortcut,&QShortcut::activated,this,[this]{pasteClipboardImage();});
        shortcut(QKeySequence(Qt::Key_F2),[this]{if(view->hasFocus())editCanvasText(selectedId());});
        rebuild();
    }
    bool confirmDiscard(){
        commitMovement();
        if(!history.dirty())return true;
        const auto choice=QMessageBox::warning(this,tr("Thiết kế chưa lưu"),tr("Bạn có muốn lưu thiết kế trước khi tiếp tục?"),QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Save);
        return choice==QMessageBox::Discard||(choice==QMessageBox::Save&&saveFile());
    }
    ~DesignPage() override {if(scene)disconnect(scene,nullptr,this,nullptr);}
    bool openFile(const QString& path){
        Document d;if(!load(path,&d)){QMessageBox::warning(this,tr("Mở thiết kế"),tr("Tệp thiết kế không hợp lệ hoặc vượt giới hạn."));return false;}
        if(d.diagram!=isDiagram()){QMessageBox::information(this,tr("Mở thiết kế"),tr("Hãy mở tệp trong đúng không gian Design hoặc Diagram."));return false;}
        return openDocument(std::move(d),path);
    }
    bool openDocument(Document d,const QString& path){
        if(!valid(d)||!confirmDiscard())return false;
        history.reset(std::move(d));filePath=path;rebuild();view->fitPage();return true;
    }
    void newDocument(bool diagram){
        if(!confirmDiscard())return;
        Document d;d.diagram=diagram;history.reset(d);filePath.clear();rebuild();view->fitPage();
    }
    bool isDiagram()const{return history.document().diagram;}
    bool useTemplate(const QString& id){
        auto d=makeTemplate(id);
        if(d.nodes.isEmpty()||d.diagram!=isDiagram()||!valid(d)||!confirmDiscard())return false;
        Document empty;empty.diagram=d.diagram;history.reset(empty);filePath.clear();
        if(!history.apply(std::move(d)))return false;
        rebuild();view->fitPage();return true;
    }
    bool saveFile(bool saveAs=false){
        commitMovement();
        auto path=saveAs?QString():filePath;
        if(path.isEmpty())path=QFileDialog::getSaveFileName(this,tr("Lưu thiết kế"),{},tr("Basic Design (*.dungdesign)"));
        if(path.isEmpty())return false;
        if(!path.endsWith(".dungdesign",Qt::CaseInsensitive))path+=".dungdesign";
        if(!save(history.document(),path)){QMessageBox::warning(this,tr("Lưu thiết kế"),tr("Không ghi được tệp. Bản cũ vẫn được giữ."));return false;}
        filePath=path;history.markSaved();updateStatus();return true;
    }
    bool pasteClipboardImage(){
        const auto* mime=QApplication::clipboard()->mimeData();if(!mime||!mime->hasImage())return false;
        QImage image=QApplication::clipboard()->image();
        if(image.isNull()||qint64(image.width())*image.height()>40000000)return false;
        if(image.width()>2048||image.height()>2048)image=image.scaled(QSize(2048,2048),Qt::KeepAspectRatio,Qt::SmoothTransformation);
        if(image.isNull())return false;
        commitMovement();auto d=history.document();Node n;n.id=d.nextId++;n.kind="image";n.image=std::move(image);
        const QSize size=n.image.size().scaled(QSize(480,360),Qt::KeepAspectRatio);
        n.bounds=QRectF(QPointF(d.page.width()*.35,d.page.height()*.30),QSizeF(qMax(4,size.width()),qMax(4,size.height())));
        d.nodes.append(n);if(!valid(d))return false;apply(std::move(d),n.id);return true;
    }
    QImage renderForOffice(){commitMovement();return renderDocument(history.document());}
    void setOfficeImageTarget(std::function<void(const QImage&)> target){officeImageTarget=std::move(target);if(auto* b=findChild<QPushButton*>("DesignSendOffice"))b->setEnabled(bool(officeImageTarget));}
    void exportPng(){
        commitMovement();const auto& d=history.document();
        auto path=QFileDialog::getSaveFileName(this,tr("Xuất ảnh"),{},tr("PNG (*.png)"));if(path.isEmpty())return;
        if(!path.endsWith(".png",Qt::CaseInsensitive))path+=".png";
        const auto image=renderDocument(d);QSaveFile f(path);f.setDirectWriteFallback(false);
        if(!f.open(QIODevice::WriteOnly)||!image.save(&f,"PNG")||!f.commit())QMessageBox::warning(this,tr("Xuất PNG"),tr("Không ghi được ảnh."));
    }
    void exportPdf(){
        commitMovement();
        auto path=QFileDialog::getSaveFileName(this,tr("Xuất PDF"),{},tr("PDF (*.pdf)"));if(path.isEmpty())return;
        if(!path.endsWith(".pdf",Qt::CaseInsensitive))path+=".pdf";
        if(!writePdf(history.document(),path))QMessageBox::warning(this,tr("Xuất PDF"),tr("Không ghi được tài liệu PDF."));
    }
private:
    QVector<int> selectedIds()const{
        QVector<int> ids;for(auto* i:scene->selectedItems())if(auto* item=dynamic_cast<Item*>(i))ids.append(item->node.id);return ids;
    }
    int selectedId()const{const auto ids=selectedIds();return ids.size()==1?ids.first():0;}
    static Node* find(Document& d,int id){for(auto& n:d.nodes)if(n.id==id)return &n;return nullptr;}
    void updateStatus(){
        const auto& d=history.document();title->setText(d.diagram?tr("Basic Diagram"):tr("Basic Design"));
        status->setText(tr("%1 × %2 px · %3 đối tượng · %4").arg(d.page.width()).arg(d.page.height()).arg(d.nodes.size()).arg(history.dirty()?tr("Chưa lưu"):tr("Đã lưu")));
        undoButton->setEnabled(history.canUndo());redoButton->setEnabled(history.canRedo());
    }
    void rebuild(int selected=0){
        rebuilding=true;items.clear();edgeItems.clear();incidentEdges.clear();scene->clear();
        const auto& d=history.document();scene->setSceneRect(QRectF(QPointF(0,0),QSizeF(d.page)));
        auto* paper=scene->addRect(scene->sceneRect(),Qt::NoPen,QBrush(d.background));paper->setZValue(-2);
        int z=0;for(const auto& n:d.nodes){auto* i=new Item(n);scene->addItem(i);i->setZValue(z++);items.insert(n.id,i);i->moved=[this,id=n.id]{if(!rebuilding)refreshLinks(id);};i->snapMoved=[this](Item* item){snapItem(item);};if(n.id==selected&&!n.locked&&!n.hidden)i->setSelected(true);}
        for(const auto& e:d.links){auto* edge=scene->addPath(QPainterPath(),QPen(e.color,3,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));edge->setZValue(-1);incidentEdges[e.from].append(edgeItems.size());incidentEdges[e.to].append(edgeItems.size());edgeItems.append(edge);}
        refreshLinks();rebuildLayers(selected);
        rebuilding=false;refreshInspector();updateStatus();
    }
    void apply(Document d,int selected=0){
        if(!history.apply(std::move(d))){QMessageBox::warning(this,tr("Thiết kế"),tr("Vượt giới hạn kích thước, số đối tượng hoặc bộ nhớ ảnh."));rebuild(selected);return;}
        rebuild(selected);
    }
    void commitMovement(){
        auto d=history.document();bool changed=false;
        for(auto* raw:scene->items())if(auto* i=dynamic_cast<Item*>(raw)){
            if(auto* n=find(d,i->node.id);n&&(n->bounds.topLeft()!=i->pos()||n->bounds.size()!=i->node.bounds.size())){
                n->bounds=QRectF(i->pos(),i->node.bounds.size());changed=true;
            }
        }
        if(changed){if(!history.apply(std::move(d)))rebuild();else{refreshLinks();updateStatus();refreshInspector();}}
    }
    void refreshInspector(){
        const auto ids=selectedIds();const auto id=selectedId();const auto& d=history.document();
        bool grouped=false;for(const auto& n:d.nodes)if(ids.contains(n.id)&&n.group){grouped=true;break;}
        if(id){QSignalBlocker block(layers);for(int i=0;i<layers->count();++i)if(layers->item(i)->data(Qt::UserRole).toInt()==id){layers->setCurrentRow(i);break;}}
        updateLockButton();
        properties->setVisible(id!=0);editTools->setVisible(id!=0);multiTools->setVisible(ids.size()>1);
        linkButton->setVisible(d.diagram);unlinkButton->setVisible(d.diagram);
        routeStyle->setVisible(d.diagram);routeButton->setVisible(d.diagram);autoLayoutBtn->setVisible(d.diagram);
        bool linked=false;if(ids.size()==2&&!grouped)for(const auto& e:d.links)if(ids.contains(e.from)&&ids.contains(e.to)){linked=true;break;}
        routeButton->setEnabled(linked);autoLayoutBtn->setEnabled(!d.nodes.isEmpty());
        linkButton->setEnabled(ids.size()==2);unlinkButton->setEnabled(ids.size()==2);
        distributeH->setEnabled(ids.size()>=3&&!grouped);distributeV->setEnabled(ids.size()>=3&&!grouped);
        for(auto* b:{alignLeft,alignTop,alignH,alignV})b->setEnabled(!grouped);
        groupBtn->setEnabled(ids.size()>=2&&!grouped);ungroupBtn->setEnabled(grouped);
        if(grouped){linkButton->setEnabled(false);unlinkButton->setEnabled(false);}
        selection->setText(ids.isEmpty()?tr("Chọn đối tượng để chỉnh sửa"):ids.size()>1?tr("Đang chọn %1 đối tượng · kéo để di chuyển").arg(ids.size()):tr("Thuộc tính đối tượng"));
        if(!id)return;
        for(const auto& n:d.nodes)if(n.id==id){
            const bool picture=n.kind=="image",hasText=!picture&&n.kind!="arrow";
            text->setPlainText(n.text);text->setEnabled(hasText);font->setEnabled(hasText);font->setValue(n.font);
            typography->setVisible(hasText);family->setCurrentFont(n.fontFamily.isEmpty()?QApplication::font():QFont(n.fontFamily));
            originalFamily=n.fontFamily;displayedFamily=family->currentFont().family();
            boldBtn->setChecked(n.bold);italicBtn->setChecked(n.italic);underlineBtn->setChecked(n.underline);
            horizontalAlign->setCurrentIndex(n.textAlign);verticalAlign->setCurrentIndex(n.verticalAlign);
            letterSpacing->setValue(n.letterSpacing);shadowCheck->setChecked(n.textShadow);
            shapeEdit->setVisible(!picture&&n.kind!="text");
            imageEdit->setVisible(picture);fillEdit->setVisible(!picture&&n.kind!="text"&&n.kind!="arrow");
            strokeEdit->setVisible(!picture&&n.kind!="text");inkEdit->setVisible(hasText);
            x->setValue(n.bounds.x());y->setValue(n.bounds.y());w->setValue(n.bounds.width());h->setValue(n.bounds.height());rotation->setValue(n.rotation);objectOpacity->setValue(n.opacity);break;
        }
    }
    void editCanvasText(int id){
        commitMovement();
        auto d=history.document();auto* n=find(d,id);auto* item=items.value(id);
        if(!n||!item||n->locked||n->group||n->kind=="image"||n->kind=="arrow")return;
        // An anchored modal editor avoids losing text when switching workspaces.
        // Use the existing model and renderer, not a second editable scene graph.
        QDialog dialog(this,Qt::Dialog|Qt::FramelessWindowHint);
        dialog.setObjectName("DesignCanvasTextDialog");dialog.setWindowTitle(tr("Sửa chữ"));
        auto* root=new QVBoxLayout(&dialog);root->setContentsMargins(10,10,10,10);
        dialog.setStyleSheet("QDialog#DesignCanvasTextDialog{background:palette(window);border:1px solid #2563EB;border-radius:6px;}");
        auto* hint=new QLabel(tr("Sửa nội dung · Ctrl+Enter để áp dụng · Esc để hủy"),&dialog);hint->setWordWrap(true);root->addWidget(hint);
        auto* editor=new QTextEdit(&dialog);editor->setObjectName("DesignCanvasTextEditor");editor->setAcceptRichText(false);editor->setPlainText(n->text);
        QFont f=editor->font();if(!n->fontFamily.isEmpty())f.setFamily(n->fontFamily);
        f.setPixelSize(qBound(13,qRound(n->font*qAbs(view->transform().m11())),48));f.setBold(n->bold);f.setItalic(n->italic);f.setUnderline(n->underline);
        editor->setFont(f);editor->setAlignment(n->textAlign==0?Qt::AlignLeft:n->textAlign==2?Qt::AlignRight:Qt::AlignHCenter);
        root->addWidget(editor,1);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);root->addWidget(buttons);
        auto* ok=buttons->button(QDialogButtonBox::Ok);
        auto update=[&]{ok->setEnabled(editor->toPlainText().size()<=16000);};
        connect(editor,&QTextEdit::textChanged,&dialog,update);update();
        connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{if(ok->isEnabled())dialog.accept();});
        connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        auto* enter=new QShortcut(QKeySequence(Qt::CTRL|Qt::Key_Return),&dialog);connect(enter,&QShortcut::activated,&dialog,[&]{if(ok->isEnabled())dialog.accept();});
        const auto bounds=view->mapFromScene(item->mapRectToScene(QRectF(0,0,n->bounds.width(),n->bounds.height()))).boundingRect();
        const auto anchor=view->viewport()->mapToGlobal(bounds.topLeft());
        auto* screen=QGuiApplication::screenAt(anchor);if(!screen)screen=QGuiApplication::primaryScreen();
        if(screen){
            const QRect available=screen->availableGeometry();
            const int width=qMin(available.width(),qBound(300,bounds.width(),680));
            const int height=qMin(available.height(),qBound(170,bounds.height()+86,460));
            dialog.resize(width,height);
            dialog.move(qBound(available.left(),anchor.x(),available.right()-width+1),qBound(available.top(),anchor.y(),available.bottom()-height+1));
        }else dialog.resize(360,220);
        editor->selectAll();editor->setFocus();
        if(dialog.exec()!=QDialog::Accepted)return;
        const auto content=editor->toPlainText();if(content==n->text||content.size()>16000)return;
        n->text=content;apply(std::move(d),id);view->setFocus();
    }
    void applyProperties(){
        auto d=history.document();const int id=selectedId();auto* n=find(d,id);if(!n)return;
        n->text=text->toPlainText();n->font=font->value();
        if(n->kind!="image"&&n->kind!="arrow"){
            const auto current=family->currentFont().family();n->fontFamily=current==displayedFamily?originalFamily:current;
            n->bold=boldBtn->isChecked();n->italic=italicBtn->isChecked();n->underline=underlineBtn->isChecked();
            n->textAlign=horizontalAlign->currentIndex();n->verticalAlign=verticalAlign->currentIndex();
            n->letterSpacing=letterSpacing->value();n->textShadow=shadowCheck->isChecked();
        }
        n->bounds={x->value(),y->value(),w->value(),h->value()};n->rotation=rotation->value();n->opacity=objectOpacity->value();apply(std::move(d),id);
    }
    void add(const QString& kind,QImage image={}){
        auto d=history.document();Node n;n.id=d.nextId++;n.kind=kind;n.image=std::move(image);
        n.bounds.moveTopLeft(QPointF(d.page.width()*.35+(d.nodes.size()%6)*12,d.page.height()*.30+(d.nodes.size()%6)*12));
        if(kind=="text"){n.text=tr("Nhập nội dung");n.bounds.setSize({320,100});}
        else if(kind=="rect"||kind=="ellipse"||kind=="diamond"){if(d.diagram)n.text=tr("Nội dung");}
        if(kind=="image")n.bounds.setSize(QSizeF(n.image.size().scaled(QSize(480,360),Qt::KeepAspectRatio)));
        d.nodes.append(n);apply(std::move(d),n.id);
    }
    void editPicture(){
        auto d=history.document();const int id=selectedId();auto* n=find(d,id);
        if(!n||n->kind!="image")return;
        QDialog dialog(this);dialog.setWindowTitle(tr("Chỉnh sửa ảnh"));dialog.resize(760,520);
        auto* root=new QVBoxLayout(&dialog);auto* row=new QHBoxLayout;root->addLayout(row,1);
        auto* preview=new QLabel(&dialog);preview->setAlignment(Qt::AlignCenter);preview->setMinimumSize(300,260);
        preview->setStyleSheet("background:#E2E8F0;border-radius:6px;");row->addWidget(preview,1);
        auto* form=new QFormLayout;row->addLayout(form);
        auto spin=[&](const QString& label,int lo,int hi,int value){
            auto* s=new QSpinBox(&dialog);s->setRange(lo,hi);s->setValue(value);s->setSuffix("%");form->addRow(label,s);return s;
        };
        auto* brightness=spin(tr("Độ sáng"),-100,100,n->adjustments.brightness);
        auto* contrast=spin(tr("Tương phản"),-100,100,n->adjustments.contrast);
        auto* saturation=spin(tr("Bão hòa"),-100,100,n->adjustments.saturation);
        auto* opacity=spin(tr("Độ đậm"),0,100,n->adjustments.opacity);
        auto* left=spin(tr("Cắt trái"),0,99,qRound(n->crop.left()*100));
        auto* top=spin(tr("Cắt trên"),0,99,qRound(n->crop.top()*100));
        auto* right=spin(tr("Cắt phải"),0,99,qRound((1-n->crop.right())*100));
        auto* bottom=spin(tr("Cắt dưới"),0,99,qRound((1-n->crop.bottom())*100));
        auto check=[&](const QString& name,bool checked){auto* b=new QCheckBox(name,&dialog);b->setChecked(checked);form->addRow(b);return b;};
        auto* gray=check(tr("Đen trắng"),n->adjustments.gray);
        auto* horizontal=check(tr("Lật ngang"),n->adjustments.flipH);
        auto* vertical=check(tr("Lật dọc"),n->adjustments.flipV);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel|QDialogButtonBox::Reset,&dialog);root->addWidget(buttons);
        auto settings=[&](Node& v){
            v.adjustments={brightness->value(),contrast->value(),saturation->value(),opacity->value(),gray->isChecked(),horizontal->isChecked(),vertical->isChecked()};
            if(left->value()+right->value()>=100||top->value()+bottom->value()>=100)return false;
            v.crop={left->value()/100.,top->value()/100.,(100-left->value()-right->value())/100.,(100-top->value()-bottom->value())/100.};return true;
        };
        Node small=*n;small.image=n->image.scaled(QSize(480,360),Qt::KeepAspectRatio,Qt::SmoothTransformation);
        QTimer debounce(&dialog);debounce.setSingleShot(true);debounce.setInterval(45);
        auto update=[&]{
            Node draft=small;const bool ok=settings(draft);
            buttons->button(QDialogButtonBox::Ok)->setEnabled(ok);
            if(!ok){preview->setText(tr("Vùng cắt không hợp lệ"));return;}
            const auto image=adjustedPicture(draft);
            preview->setPixmap(QPixmap::fromImage(image.scaled(QSize(460,360),Qt::KeepAspectRatio,Qt::SmoothTransformation)));
        };
        connect(&debounce,&QTimer::timeout,&dialog,update);
        for(auto* s:{brightness,contrast,saturation,opacity,left,top,right,bottom})
            connect(s,qOverload<int>(&QSpinBox::valueChanged),&dialog,[&]{debounce.start();});
        for(auto* b:{gray,horizontal,vertical})connect(b,&QCheckBox::toggled,&dialog,[&]{debounce.start();});
        connect(buttons->button(QDialogButtonBox::Reset),&QPushButton::clicked,&dialog,[&]{
            for(auto* s:{brightness,contrast,saturation,left,top,right,bottom})s->setValue(0);
            opacity->setValue(100);gray->setChecked(false);horizontal->setChecked(false);vertical->setChecked(false);
        });
        connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
        connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        update();
        if(dialog.exec()==QDialog::Accepted&&settings(*n))apply(std::move(d),id);
    }
    void insertImage(){
        const auto path=QFileDialog::getOpenFileName(this,tr("Chèn ảnh"),{},tr("Hình ảnh (*.png *.jpg *.jpeg *.webp *.bmp)"));
        if(path.isEmpty())return;QFile f(path);
        if(!f.open(QIODevice::ReadOnly)||f.size()>64LL*1024*1024){QMessageBox::warning(this,tr("Ảnh"),tr("Không đọc được ảnh."));return;}
        auto image=readImage(&f);if(image.isNull()){QMessageBox::warning(this,tr("Ảnh"),tr("Ảnh không hợp lệ hoặc quá lớn."));return;}
        add("image",std::move(image));
    }
    void editShape(){
        commitMovement();auto d=history.document();const int id=selectedId();auto* n=find(d,id);
        if(!n||n->kind=="image"||n->kind=="text")return;
        QDialog dialog(this);dialog.setWindowTitle(tr("Hiệu ứng hình khối"));dialog.resize(540,460);
        auto* root=new QVBoxLayout(&dialog);auto* preview=new QLabel(&dialog);preview->setAlignment(Qt::AlignCenter);preview->setMinimumHeight(130);root->addWidget(preview);
        auto* form=new QFormLayout;root->addLayout(form);
        Node draft=*n;
        auto* gradient=new QCheckBox(tr("Gradient hai màu"),&dialog);gradient->setChecked(draft.gradient);form->addRow(gradient);
        auto spin=[&](const QString& label,int max,int value){auto* s=new QSpinBox(&dialog);s->setRange(0,max);s->setValue(value);form->addRow(label,s);return s;};
        auto* angle=spin(tr("Góc gradient"),360,draft.gradientAngle);
        auto* width=spin(tr("Độ dày viền"),40,draft.strokeWidth);
        auto* style=new QComboBox(&dialog);style->addItems({tr("Liền"),tr("Gạch"),tr("Chấm")});style->setCurrentIndex(draft.strokeStyle);form->addRow(tr("Kiểu viền"),style);
        auto* radius=spin(tr("Bo góc"),100,draft.cornerRadius);radius->setEnabled(n->kind=="rect");
        auto* shadow=new QCheckBox(tr("Bóng đổ hình"),&dialog);shadow->setChecked(draft.shapeShadow);form->addRow(shadow);
        auto* offset=spin(tr("Độ lệch bóng"),40,draft.shadowOffset);
        auto update=[&]{
            draft.gradient=gradient->isChecked();draft.gradientAngle=angle->value();draft.strokeWidth=width->value();draft.strokeStyle=style->currentIndex();
            draft.cornerRadius=radius->value();draft.shapeShadow=shadow->isChecked();draft.shadowOffset=offset->value();
            QImage img(400,130,QImage::Format_ARGB32_Premultiplied);img.fill(QColor("#F1F5F9"));QPainter p(&img);
            Node sample=draft;sample.bounds.setSize(QSizeF(280,72));sample.text.clear();p.translate(40,14);paintNode(&p,sample);p.end();preview->setPixmap(QPixmap::fromImage(img));
        };
        auto color=[&](const QString& label,QColor* target){
            auto* b=new QPushButton(&dialog);auto swatch=[b,target]{b->setText(target->name(QColor::HexArgb));b->setStyleSheet("border-left:16px solid "+target->name()+";");};swatch();form->addRow(label,b);
            connect(b,&QPushButton::clicked,&dialog,[&,target,swatch]{const auto c=QColorDialog::getColor(*target,&dialog,tr("Chọn màu"),QColorDialog::ShowAlphaChannel);if(c.isValid()){*target=c;swatch();update();}});
        };
        color(tr("Màu đầu"),&draft.fill);color(tr("Màu cuối"),&draft.fillEnd);color(tr("Màu viền"),&draft.stroke);color(tr("Màu bóng"),&draft.shadowColor);
        for(auto* s:{angle,width,radius,offset})connect(s,qOverload<int>(&QSpinBox::valueChanged),&dialog,[&]{update();});
        for(auto* check:{gradient,shadow})connect(check,&QCheckBox::toggled,&dialog,[&]{update();});
        connect(style,&QComboBox::currentIndexChanged,&dialog,[&]{update();});
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);root->addWidget(buttons);
        connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        update();if(dialog.exec()==QDialog::Accepted){*n=draft;apply(std::move(d),id);}
    }
    void changeColor(int field){
        auto d=history.document();int id=selectedId();auto* n=find(d,id);if(!n)return;
        QColor* color=field==0?&n->fill:field==1?&n->stroke:&n->ink;
        const auto value=QColorDialog::getColor(*color,this,tr("Chọn màu"),QColorDialog::ShowAlphaChannel);
        if(value.isValid()){*color=value;apply(std::move(d),id);}
    }
    void layer(bool up){
        auto d=history.document();int id=selectedId();for(int i=0;i<d.nodes.size();++i)if(d.nodes[i].id==id){
            int dest=i+(up?1:-1);if(dest>=0&&dest<d.nodes.size()){d.nodes.move(i,dest);apply(std::move(d),id);}return;
        }
    }
    void rebuildLayers(int selected){
        QSignalBlocker block(layers);layers->clear();
        const auto& nodes=history.document().nodes;
        for(qsizetype i=nodes.size();i>0;--i){
            const auto& n=nodes[i-1];
            QString kind=n.kind=="image"?tr("Ảnh"):n.kind=="text"?tr("Chữ"):n.kind=="ellipse"?tr("Hình tròn"):n.kind=="diamond"?tr("Hình thoi"):n.kind=="arrow"?tr("Mũi tên"):tr("Hình chữ nhật");
            QString name=n.layerName.isEmpty()?n.text.simplified().left(32):n.layerName;if(name.isEmpty())name=kind;
            auto* row=new QListWidgetItem((n.hidden?QStringLiteral("◌ "):QString())+(n.locked?QStringLiteral("🔒 "):QString())+name+(n.group?tr(" · Nhóm %1").arg(n.group):QString()),layers);
            row->setData(Qt::UserRole,n.id);row->setToolTip(kind+tr(" · ID %1").arg(n.id));
            if(n.locked||n.hidden)row->setForeground(QColor("#64748B"));
            if(n.id==selected)layers->setCurrentItem(row);
        }
        filterLayers();updateLockButton();
    }
    void filterLayers(){
        QSignalBlocker block(layers);const auto query=layerSearch->text().trimmed();
        for(int i=0;i<layers->count();++i){auto* row=layers->item(i);row->setHidden(!row->text().contains(query,Qt::CaseInsensitive)&&!row->toolTip().contains(query,Qt::CaseInsensitive));}
        if(layers->currentItem()&&layers->currentItem()->isHidden())layers->setCurrentRow(-1);updateLockButton();
    }
    void updateLockButton(){
        auto* row=layers->currentItem();auto* item=row?items.value(row->data(Qt::UserRole).toInt()):nullptr;
        if(row&&row->isHidden())item=nullptr;
        lockBtn->setEnabled(item!=nullptr);lockBtn->setText(item&&item->node.locked?tr("Mở khóa"):tr("Khóa"));
        visibilityBtn->setEnabled(item!=nullptr);visibilityBtn->setText(item&&item->node.hidden?tr("Hiện"):tr("Ẩn"));
        renameBtn->setEnabled(item!=nullptr);frontBtn->setEnabled(item&&!item->node.locked);backBtn->setEnabled(item&&!item->node.locked);
    }
    int currentLayerId()const{auto* row=layers->currentItem();return row&&!row->isHidden()?row->data(Qt::UserRole).toInt():0;}
    void renameLayer(){
        commitMovement();const int id=currentLayerId();auto d=history.document();auto* n=find(d,id);if(!n)return;
        bool ok=false;const auto name=QInputDialog::getText(this,tr("Đổi tên layer"),tr("Tên layer (tối đa 128 ký tự)"),QLineEdit::Normal,n->layerName,&ok).trimmed();
        if(ok&&name.size()<=128&&name!=n->layerName){n->layerName=name;apply(std::move(d),id);}
    }
    void toggleLayerVisibility(){
        commitMovement();const int id=currentLayerId();auto d=history.document();auto* n=find(d,id);if(!n)return;
        const bool hidden=!n->hidden;const int group=n->group;
        for(auto& x:d.nodes)if(x.id==id||(group&&x.group==group))x.hidden=hidden;
        apply(std::move(d),id);if(!hidden)expandGroupSelection();
    }
    void moveLayerExtreme(bool front){
        commitMovement();const int id=currentLayerId();auto d=history.document();auto* n=find(d,id);if(!n||n->locked)return;
        const int group=n->group;QVector<Node> chosen,rest;
        for(const auto& x:d.nodes)(x.id==id||(group&&x.group==group)?chosen:rest).append(x);
        QVector<Node> reordered=front?rest:chosen;reordered+=front?chosen:rest;
        bool changed=false;for(int i=0;i<d.nodes.size();++i)if(d.nodes[i].id!=reordered[i].id){changed=true;break;}
        if(changed){d.nodes=std::move(reordered);apply(std::move(d),id);expandGroupSelection();}
    }
    void toggleLayerLock(){
        commitMovement();const int id=currentLayerId();if(!id)return;auto d=history.document();auto* n=find(d,id);if(!n)return;
        const bool lock=!n->locked;const int group=n->group;
        for(auto& x:d.nodes)if(x.id==id||(group&&x.group==group))x.locked=lock;
        apply(std::move(d),id);if(!lock)expandGroupSelection();
    }
    void snapItem(Item* item){
        view->clearGuides();
        if(!snapCheck->isChecked()||!item||item->node.locked||!item->isSelected()||item->node.group||scene->selectedItems().size()!=1||
           QApplication::keyboardModifiers().testFlag(Qt::AltModifier))return;
        const qreal threshold=6./qMax(qreal(.01),qAbs(view->transform().m11()));
        const auto rect=item->mapRectToScene(QRectF(0,0,item->node.bounds.width(),item->node.bounds.height()));
        const auto page=scene->sceneRect();
        qreal dx=0,dy=0,bestX=threshold,bestY=threshold,gx=0,gy=0;bool foundX=false,foundY=false;
        auto consider=[&](const QRectF& target){
            for(qreal a:{rect.left(),rect.center().x(),rect.right()})for(qreal b:{target.left(),target.center().x(),target.right()})
                if(qAbs(b-a)<bestX){bestX=qAbs(b-a);dx=b-a;gx=b;foundX=true;}
            for(qreal a:{rect.top(),rect.center().y(),rect.bottom()})for(qreal b:{target.top(),target.center().y(),target.bottom()})
                if(qAbs(b-a)<bestY){bestY=qAbs(b-a);dy=b-a;gy=b;foundY=true;}
        };
        consider(page);
        for(auto* other:items)if(other!=item&&!other->node.hidden)consider(other->mapRectToScene(QRectF(0,0,other->node.bounds.width(),other->node.bounds.height())));
        if(foundX||foundY)item->moveBy(dx,dy);
        if(foundX)view->guides.append(QLineF(gx,page.top(),gx,page.bottom()));
        if(foundY)view->guides.append(QLineF(page.left(),gy,page.right(),gy));
        if(foundX||foundY)view->viewport()->update();
    }
    void expandGroupSelection(){
        QSet<int> groups;for(auto* raw:scene->selectedItems())if(auto* i=dynamic_cast<Item*>(raw);i&&i->node.group)groups.insert(i->node.group);
        for(auto* i:items)if(!i->node.locked&&groups.contains(i->node.group))i->setSelected(true);
    }
    void groupSelected(){
        commitMovement();const auto ids=selectedIds();if(ids.size()<2)return;
        auto d=history.document();for(const auto& n:d.nodes)if(ids.contains(n.id)&&n.group)return;
        const int group=d.nextId++;for(auto& n:d.nodes)if(ids.contains(n.id))n.group=group;
        apply(std::move(d));for(int id:ids)if(auto* i=items.value(id))i->setSelected(true);
    }
    void ungroupSelected(){
        commitMovement();expandGroupSelection();const auto ids=selectedIds();auto d=history.document();bool changed=false;
        for(auto& n:d.nodes)if(ids.contains(n.id)&&n.group){n.group=0;changed=true;}
        if(changed){apply(std::move(d));for(int id:ids)if(auto* i=items.value(id))i->setSelected(true);}
    }
    void duplicate(){
        auto d=history.document();auto* n=find(d,selectedId());if(!n)return;Node copy=*n;copy.id=d.nextId++;copy.group=0;copy.bounds.translate(20,20);
        d.nodes.append(copy);apply(std::move(d),copy.id);
    }
    void removeSelected(){
        commitMovement();expandGroupSelection();
        auto d=history.document();const auto ids=selectedIds();if(ids.isEmpty())return;
        for(int i=int(d.nodes.size())-1;i>=0;--i)if(ids.contains(d.nodes[i].id))d.nodes.removeAt(i);
        for(int i=int(d.links.size())-1;i>=0;--i)if(ids.contains(d.links[i].from)||ids.contains(d.links[i].to))d.links.removeAt(i);
        apply(std::move(d));
    }
    void refreshLinks(int nodeId=0){
        const auto& links=history.document().links;
        QVector<RouteObstacle> obstacles;
        if(!nodeId)for(const auto& n:history.document().nodes)if(!n.hidden)obstacles.append(routeObstacle(n));
        auto update=[&](qsizetype i){
            if(i<0||i>=links.size()||i>=edgeItems.size())return;
            const auto& e=links[i];const auto* a=items.value(e.from);const auto* b=items.value(e.to);
            if(!a||!b)return;
            edgeItems[i]->setVisible(!a->node.hidden&&!b->node.hidden);
            Node from=a->node,to=b->node;from.bounds.moveTopLeft(a->pos());to.bounds.moveTopLeft(b->pos());
            edgeItems[i]->setPath(nodeId?linkPath(from,to,e.route):routedLink(from,to,e.route,obstacles,scene->sceneRect()));
        };
        if(nodeId){const auto it=incidentEdges.constFind(nodeId);if(it!=incidentEdges.constEnd())for(auto i:it.value())update(i);}
        else for(qsizetype i=0;i<links.size();++i)update(i);
    }
    void connectSelected(){
        commitMovement();
        auto d=history.document();const auto ids=selectedIds();if(ids.size()!=2||!d.diagram)return;
        auto* a=find(d,ids[0]);auto* b=find(d,ids[1]);if(!a||!b)return;
        const auto x=a->bounds.center(),y=b->bounds.center();
        if((qAbs(x.x()-y.x())>=qAbs(x.y()-y.y())&&x.x()>y.x())||
           (qAbs(x.x()-y.x())<qAbs(x.y()-y.y())&&x.y()>y.y()))std::swap(a,b);
        for(const auto& e:d.links)if((e.from==a->id&&e.to==b->id)||(e.to==a->id&&e.from==b->id))return;
        d.links.append({a->id,b->id,QColor("#315B98"),routeStyle->currentIndex()});apply(std::move(d));
    }
    void changeLinkRoute(){
        commitMovement();const auto ids=selectedIds();if(ids.size()!=2)return;
        auto d=history.document();bool changed=false;
        for(auto& e:d.links)if(ids.contains(e.from)&&ids.contains(e.to)&&e.route!=routeStyle->currentIndex()){e.route=routeStyle->currentIndex();changed=true;}
        if(changed){apply(std::move(d));for(int id:ids)if(auto* i=items.value(id))i->setSelected(true);}
    }
    void autoLayout(){
        commitMovement();auto d=history.document();QString error;
        if(!layoutDiagram(d,&error)){QMessageBox::information(this,tr("Tự bố trí sơ đồ"),error);return;}
        apply(std::move(d));view->fitPage();
    }
    void disconnectSelected(){
        commitMovement();
        auto d=history.document();const auto ids=selectedIds();if(ids.size()!=2)return;
        bool changed=false;
        for(int i=int(d.links.size())-1;i>=0;--i)if(ids.contains(d.links[i].from)&&ids.contains(d.links[i].to)){d.links.removeAt(i);changed=true;}
        if(changed)apply(std::move(d));
    }
    void alignSelected(bool vertical,bool center){
        commitMovement();
        auto d=history.document();const auto ids=selectedIds();if(ids.size()<2)return;
        QRectF bounds;for(const auto& n:d.nodes)if(ids.contains(n.id))bounds=bounds.isNull()?n.bounds:bounds.united(n.bounds);
        for(auto& n:d.nodes)if(ids.contains(n.id)){
            if(vertical)n.bounds.moveTop(center?bounds.center().y()-n.bounds.height()/2:bounds.top());
            else n.bounds.moveLeft(center?bounds.center().x()-n.bounds.width()/2:bounds.left());
        }
        apply(std::move(d));
        for(int id:ids)if(auto* i=items.value(id))i->setSelected(true);
    }
    void distributeSelected(bool vertical){
        commitMovement();
        const auto ids=selectedIds();if(ids.size()<3)return;
        auto d=history.document();QVector<Node*> nodes;
        for(auto& n:d.nodes)if(ids.contains(n.id))nodes.append(&n);
        auto start=[&](const Node* n){return vertical?n->bounds.top():n->bounds.left();};
        auto extent=[&](const Node* n){return vertical?n->bounds.height():n->bounds.width();};
        std::stable_sort(nodes.begin(),nodes.end(),[&](const Node* a,const Node* b){return start(a)<start(b);});
        qreal total=0;for(const auto* n:nodes)total+=extent(n);
        const qreal gap=(start(nodes.last())+extent(nodes.last())-start(nodes.first())-total)/(nodes.size()-1);
        qreal pos=start(nodes.first())+extent(nodes.first())+gap;
        for(qsizetype i=1;i<nodes.size()-1;++i){
            if(vertical)nodes[i]->bounds.moveTop(pos);else nodes[i]->bounds.moveLeft(pos);
            pos+=extent(nodes[i])+gap;
        }
        apply(std::move(d));for(int id:ids)if(auto* i=items.value(id))i->setSelected(true);
    }
    void chooseTemplate(){
        QDialog dialog(this);dialog.setWindowTitle(tr("Kho mẫu offline"));dialog.resize(680,480);
        auto* layout=new QVBoxLayout(&dialog);
        auto* title=new QLabel(tr("Chọn mẫu để chỉnh sửa"),&dialog);title->setStyleSheet("font-size:19px;font-weight:700;");layout->addWidget(title);
        auto* help=new QLabel(tr("Mọi hình, chữ và đường nối đều có thể sửa. Mẫu sẽ mở thành tài liệu mới."),&dialog);
        help->setWordWrap(true);layout->addWidget(help);
        auto* grid=new QGridLayout;layout->addLayout(grid,1);
        QString selected;int index=0;
        for(const auto& info:templates(isDiagram())){
            auto* tile=new QWidget(&dialog);auto* col=new QVBoxLayout(tile);
            auto* preview=new QPushButton(tile);preview->setMinimumHeight(140);
            const auto model=makeTemplate(info.id);
            const auto size=model.page.scaled(QSize(260,135),Qt::KeepAspectRatio);
            preview->setIcon(QIcon(QPixmap::fromImage(renderDocument(model,size))));preview->setIconSize(size);
            preview->setAccessibleName(info.name);preview->setToolTip(info.description);col->addWidget(preview);
            auto* label=new QLabel(info.name,tile);label->setStyleSheet("font-weight:600;");col->addWidget(label);
            auto* description=new QLabel(info.description,tile);description->setWordWrap(true);col->addWidget(description);
            connect(preview,&QPushButton::clicked,&dialog,[&dialog,&selected,id=info.id]{selected=id;dialog.accept();});
            grid->addWidget(tile,index/2,index%2);++index;
        }
        auto* cancel=new QPushButton(tr("Đóng"),&dialog);layout->addWidget(cancel,0,Qt::AlignRight);
        connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
        if(dialog.exec()==QDialog::Accepted&&!selected.isEmpty())useTemplate(selected);
    }
    void changePage(){
        bool ok=false;const QString choice=QInputDialog::getItem(this,tr("Khổ thiết kế"),tr("Kích thước"),{tr("1280 × 720 · 16:9"),tr("1080 × 1080 · Vuông"),tr("1080 × 1920 · Dọc"),tr("794 × 1123 · A4")},0,false,&ok);if(!ok)return;
        auto d=history.document();d.page=choice.startsWith("1280")?QSize(1280,720):choice.startsWith("1080 × 1080")?QSize(1080,1080):choice.startsWith("1080")?QSize(1080,1920):QSize(794,1123);apply(std::move(d));view->fitPage();
    }
    void undo(){commitMovement();if(history.undo()){rebuild();view->fitPage();}}
    void redo(){if(history.redo()){rebuild();view->fitPage();}}
    std::function<void(const QImage&)> officeImageTarget;
    History history;QString filePath;bool rebuilding=false;
    QGraphicsScene* scene=nullptr;Canvas* view=nullptr;
    QLabel* title=nullptr,*status=nullptr,*selection=nullptr;
    QPushButton* undoButton=nullptr,*redoButton=nullptr;
    QWidget* properties=nullptr,*editTools=nullptr,*multiTools=nullptr;
    QPushButton* linkButton=nullptr,*unlinkButton=nullptr,*distributeH=nullptr,*distributeV=nullptr;
    QPushButton* groupBtn=nullptr,*ungroupBtn=nullptr,*alignLeft=nullptr,*alignTop=nullptr,*alignH=nullptr,*alignV=nullptr;
    QPushButton* imageEdit=nullptr,*fillEdit=nullptr,*strokeEdit=nullptr,*inkEdit=nullptr,*shapeEdit=nullptr;
    QHash<int,Item*> items;QVector<QGraphicsPathItem*> edgeItems;
    QHash<int,QVector<qsizetype>> incidentEdges;
    QCheckBox* snapCheck=nullptr;
    QComboBox* routeStyle=nullptr;QPushButton* routeButton=nullptr,*autoLayoutBtn=nullptr;
    QListWidget* layers=nullptr;QLineEdit* layerSearch=nullptr;QPushButton* lockBtn=nullptr,*visibilityBtn=nullptr,*renameBtn=nullptr,*frontBtn=nullptr,*backBtn=nullptr;
    QTextEdit* text=nullptr;QSpinBox* font=nullptr,*letterSpacing=nullptr,*objectOpacity=nullptr;
    QWidget* typography=nullptr;QFontComboBox* family=nullptr;QString originalFamily,displayedFamily;
    QPushButton* boldBtn=nullptr,*italicBtn=nullptr,*underlineBtn=nullptr;
    QComboBox* horizontalAlign=nullptr,*verticalAlign=nullptr;QCheckBox* shadowCheck=nullptr;
    QDoubleSpinBox* x=nullptr,*y=nullptr,*w=nullptr,*h=nullptr,*rotation=nullptr;
};
}
