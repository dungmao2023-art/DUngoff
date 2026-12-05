// SPDX-License-Identifier: MPL-2.0
#include "../../app/src/design/DesignPage.h"
#include "../../app/src/graphics/ImagePage.h"
#include <QApplication>
#include <QMap>
#include <QEventLoop>
#include "../../app/src/shell/IdleWarmup.h"
#include <QTemporaryDir>
#include <QDebug>
using namespace dung::design;
int main(int argc,char** argv){
    QApplication app(argc,argv);
    int fail=0;
    auto check=[&](bool ok,const char* name){qInfo()<<(ok?"PASS":"FAIL")<<name;if(!ok)++fail;};
    History history;Document d;d.diagram=true;
    Node node;node.id=d.nextId++;node.text=QString::fromUtf8("Sơ đồ tiếng Việt");node.bounds={30,40,240,100};
    d.nodes.append(node);
    Node pic;pic.id=d.nextId++;pic.kind="image";pic.image=QImage(48,32,QImage::Format_ARGB32);pic.image.fill(QColor("#0B7F93"));
    pic.bounds={300,50,144,96};d.nodes.append(pic);
    d.links.append({node.id,pic.id,QColor("#315B98")});
    const auto originalLink=linkPath(d.nodes[0],d.nodes[1]);
    auto shifted=d;shifted.nodes[1].bounds.translate(80,50);
    check(originalLink!=linkPath(shifted.nodes[0],shifted.nodes[1]),"connector follows moved endpoint");
    auto dangling=d;dangling.links[0].to=999;
    check(!valid(dangling),"reject dangling connector");
    auto duplicate=d;duplicate.links.append(d.links[0]);
    check(!valid(duplicate),"reject duplicate connector");
    check(history.apply(d)&&history.dirty(),"native model mutation");
    history.markSaved();check(!history.dirty(),"saved revision");
    auto moved=d;moved.nodes[0].bounds.translate(100,20);
    check(history.apply(moved)&&history.dirty(),"move marks unsaved");
    check(history.undo()&&!history.dirty()&&history.document().nodes[0].bounds==node.bounds,"undo returns exact saved revision");
    check(history.redo()&&history.dirty()&&history.document().nodes[0].bounds==moved.nodes[0].bounds,"redo exact position");
    QTemporaryDir dir;const auto path=dir.filePath("test.dungdesign");
    check(dir.isValid()&&save(d,path),"atomic save");
    Document reopened;check(load(path,&reopened)&&reopened.diagram&&reopened.nodes.size()==2&&
        reopened.nodes[0].text==node.text&&reopened.nodes[0].bounds==node.bounds&&
        reopened.nodes[1].image.pixelColor(0,0)==QColor("#0B7F93")&&reopened.links==d.links,"round-trip text geometry embedded image and mode");
    auto bad=d;bad.nodes[1].id=bad.nodes[0].id;
    check(!history.apply(bad)&&!valid(bad),"reject duplicate IDs");
    check(!decode(QByteArray("{\"format\":\"dung-design\",\"version\":99}"),&reopened),"reject unknown format");
    DesignPage page;page.resize(1100,700);page.show();app.processEvents();
    auto* view=page.findChild<QGraphicsView*>();check(view&&view->scene(),"real canvas initialized");
    auto* insertPanel=page.findChild<QScrollArea*>("DesignInsertPanel");
    auto* inspectorPanel=page.findChild<QScrollArea*>("DesignInspectorPanel");
    auto* insertToggle=page.findChild<QPushButton*>("DesignToggleInsert");
    auto* inspectorToggle=page.findChild<QPushButton*>("DesignToggleInspector");
    check(insertPanel&&inspectorPanel&&insertToggle&&inspectorToggle,"workspace panel controls");
    if(view&&insertPanel&&inspectorPanel&&insertToggle&&inspectorToggle){
        auto* canvasScene=view->scene();const auto initialWidth=view->width();
        insertToggle->click();inspectorToggle->click();app.processEvents();
        check(!insertPanel->isVisible()&&!inspectorPanel->isVisible()&&view->width()>initialWidth,
              "collapsed panels expand the real canvas");
        check(view->scene()==canvasScene,"panel collapse retains scene");
        insertToggle->click();inspectorToggle->click();app.processEvents();
        check(insertPanel->isVisible()&&inspectorPanel->isVisible()&&view->scene()==canvasScene,
              "restore both working panels");
    }
    auto click=[&](const QString& label){for(auto* b:page.findChildren<QPushButton*>())if(b->text()==label){b->click();app.processEvents();return true;}return false;};
    check(click(QString::fromUtf8("Văn bản")),"insert text through visible action");
    check(view&&view->scene()->items().size()==2,"text rendered as retained canvas item");
    check(click(QString::fromUtf8("Hình chữ nhật"))&&view&&view->scene()->items().size()==3,"insert shape through visible action");
    check(click(QString::fromUtf8("↶"))&&view&&view->scene()->items().size()==2,"undo actual canvas edit");
    check(click(QString::fromUtf8("↷"))&&view&&view->scene()->items().size()==3,"redo actual canvas edit");
    const auto screenshot=page.grab();check(!screenshot.isNull(),"render workspace");
    DesignPage diagram;diagram.resize(1100,700);diagram.show();app.processEvents();
    check(diagram.openDocument(d,path),"open real diagram workspace");
    auto* dv=diagram.findChild<QGraphicsView*>();
    QVector<Item*> shapes;QGraphicsPathItem* edge=nullptr;
    for(auto* raw:dv->scene()->items()){
        if(auto* item=dynamic_cast<Item*>(raw))shapes.append(item);
        if(auto* item=dynamic_cast<QGraphicsPathItem*>(raw))edge=item;
    }
    check(shapes.size()==2&&edge,"connector rendered as retained path");
    if(shapes.size()==2&&edge){
        const auto before=edge->path();shapes[0]->moveBy(40,60);app.processEvents();
        check(before!=edge->path(),"live connector follows drag before commit");
        for(auto* item:shapes)item->setSelected(true);
        auto* align=static_cast<QPushButton*>(nullptr);
        for(auto* button:diagram.findChildren<QPushButton*>())if(button->text()==QString::fromUtf8("Căn trái"))align=button;
        check(align&&align->isVisible(),"multi-selection shows alignment");
        if(align){dv->scene()->clearSelection();for(auto* item:shapes)item->setSelected(true);align->click();app.processEvents();
            QVector<qreal> xs;for(auto* raw:dv->scene()->items())if(auto* item=dynamic_cast<Item*>(raw))xs.append(item->pos().x());
            check(xs.size()==2&&qAbs(xs[0]-xs[1])<.01,"align real canvas shapes");
        }
    }

    for(bool mode:{false,true})for(const auto& info:templates(mode)){
        const auto doc=makeTemplate(info.id);
        Document copy;
        check(valid(doc)&&doc.diagram==mode&&!doc.nodes.isEmpty(),"template has valid editable objects");
        check(decode(encode(doc),&copy)&&copy.nodes.size()==doc.nodes.size()&&copy.links==doc.links,"template roundtrip retains editable nodes and links");
        const auto preview=renderDocument(doc,doc.page.scaled(QSize(320,200),Qt::KeepAspectRatio));
        bool nonBackground=false;
        for(int y=0;y<preview.height()&&!nonBackground;++y)
            for(int x=0;x<preview.width();++x)if(preview.pixelColor(x,y)!=doc.background){nonBackground=true;break;}
        check(!preview.isNull()&&nonBackground,"template produces real preview pixels");
    }
    DesignPage fresh;fresh.resize(1100,700);fresh.show();app.processEvents();
    check(fresh.useTemplate("banner"),"apply editable banner template to clean workspace");
    auto* canvas=fresh.findChild<QGraphicsView*>();
    check(canvas&&canvas->scene()->items().size()==makeTemplate("banner").nodes.size()+1,"template actual canvas items");
    check(!fresh.useTemplate("flow"),"reject template from wrong workspace");
    const auto pdfPath=dir.filePath("diagram.pdf");
    check(writePdf(makeTemplate("flow"),pdfPath),"export vector diagram PDF");
    QFile pdf(pdfPath);
    check(pdf.open(QIODevice::ReadOnly)&&pdf.size()>1000&&pdf.read(5)=="%PDF-","PDF output header and content");
    DesignPage resizePage;resizePage.resize(1100,700);resizePage.show();app.processEvents();
    Document resizeDoc;Node rect;rect.id=resizeDoc.nextId++;rect.bounds={200,150,240,140};rect.rotation=20;resizeDoc.nodes.append(rect);
    check(resizePage.openDocument(resizeDoc,QString()),"open rotated resize fixture");
    auto* rv=resizePage.findChild<QGraphicsView*>();app.processEvents();
    auto itemOf=[&]()->Item*{for(auto* raw:rv->scene()->items())if(auto* i=dynamic_cast<Item*>(raw))return i;return nullptr;};
    auto* ri=itemOf();
    if(ri){
        ri->setSelected(true);app.processEvents();
        const auto anchor=ri->mapToScene(QPointF(0,0));
        const auto start=rv->mapFromScene(ri->mapToScene(ri->resizeHandle().center()));
        const auto end=rv->mapFromScene(ri->mapToScene(ri->resizeHandle().center()+QPointF(100,60)));
        auto send=[&](QEvent::Type type,QPoint point,Qt::MouseButton button,Qt::MouseButtons buttons){
            QMouseEvent ev(type,QPointF(point),QPointF(rv->viewport()->mapToGlobal(point)),button,buttons,Qt::NoModifier);
            QApplication::sendEvent(rv->viewport(),&ev);app.processEvents();
        };
        send(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
        send(QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
        send(QEvent::MouseButtonRelease,end,Qt::LeftButton,Qt::NoButton);
        ri=itemOf();
        check(ri&&qAbs(ri->node.bounds.width()-340)<8&&qAbs(ri->node.bounds.height()-200)<8,"drag actual corner handle resizes rotated object");
        check(ri&&QLineF(anchor,ri->mapToScene(QPointF(0,0))).length()<1,"resize keeps rotated opposite corner fixed");
        for(auto* button:resizePage.findChildren<QPushButton*>())if(button->text()==QString::fromUtf8("↶")){button->click();break;}
        ri=itemOf();check(ri&&ri->node.bounds.size()==rect.bounds.size(),"undo committed resize");
        for(auto* button:resizePage.findChildren<QPushButton*>())if(button->text()==QString::fromUtf8("↷")){button->click();break;}
        ri=itemOf();check(ri&&ri->node.bounds.width()>300,"redo committed resize");
    }else check(false,"resize fixture item exists");
    Document photoDoc;Node photo;photo.id=photoDoc.nextId++;photo.kind="image";photo.bounds={100,100,200,100};
    photo.image=QImage(4,2,QImage::Format_ARGB32);
    for(int y=0;y<2;++y)for(int x=0;x<4;++x)photo.image.setPixelColor(x,y,x<2?QColor(255,0,0):QColor(0,0,255));
    photo.crop=QRectF(.5,0,.5,1);photo.adjustments.gray=true;photo.adjustments.opacity=50;
    photoDoc.nodes.append(photo);
    const auto edited=adjustedPicture(photo);
    const auto pixel=edited.pixelColor(0,0);
    check(edited.size()==QSize(2,2)&&qAbs(pixel.red()-29)<=1&&pixel.red()==pixel.green()&&pixel.green()==pixel.blue()&&pixel.alpha()==128,"non-destructive crop grayscale and alpha actual pixels");
    check(photo.image.pixelColor(0,0)==QColor(255,0,0)&&photo.image.pixelColor(3,0)==QColor(0,0,255),"source photo unchanged");
    Document photoCopy;
    check(decode(encode(photoDoc),&photoCopy)&&photoCopy.nodes.size()==1&&photoCopy.nodes[0].crop==photo.crop&&
        photoCopy.nodes[0].adjustments.key()==photo.adjustments.key()&&photoCopy.nodes[0].image.size()==photo.image.size()&&photoCopy.nodes[0].image.pixelColor(0,0)==photo.image.pixelColor(0,0)&&photoCopy.nodes[0].image.pixelColor(3,0)==photo.image.pixelColor(3,0),"photo source and editable adjustment roundtrip");
    auto invalidPhoto=photoDoc;invalidPhoto.nodes[0].adjustments.opacity=101;
    check(!valid(invalidPhoto),"reject out of range photo adjustments");
    auto changedPhoto=photo;changedPhoto.adjustments.gray=false;changedPhoto.adjustments.opacity=100;
    check(adjustedPicture(changedPhoto).pixelColor(0,0)==QColor(0,0,255),"cache separates image settings");
    History photoHistory;photoHistory.reset(photoDoc);auto resetPhoto=photoDoc;resetPhoto.nodes[0].crop=QRectF(0,0,1,1);resetPhoto.nodes[0].adjustments={};
    check(photoHistory.apply(resetPhoto)&&photoHistory.undo()&&photoHistory.document().nodes[0].crop==photo.crop&&
        photoHistory.redo()&&photoHistory.document().nodes[0].adjustments.neutral(),"undo redo non-destructive image settings");
    DesignPage photoPage;photoPage.resize(1100,700);photoPage.show();app.processEvents();
    check(photoPage.openDocument(photoDoc,QString()),"open image editing fixture");
    auto* pv=photoPage.findChild<QGraphicsView*>();
    for(auto* raw:pv->scene()->items())if(auto* i=dynamic_cast<Item*>(raw))i->setSelected(true);
    app.processEvents();
    bool visiblePhotoTools=false,visibleFill=false;
    for(auto* button:photoPage.findChildren<QPushButton*>()){
        if(button->text()==QString::fromUtf8("Chỉnh ảnh…"))visiblePhotoTools=button->isVisible();
        if(button->text()==QString::fromUtf8("Màu hình"))visibleFill=button->isVisible();
    }
    check(visiblePhotoTools&&!visibleFill,"contextual image tools hide irrelevant fill action");
    using namespace dung::graphics;
    QImage source(80,40,QImage::Format_ARGB32);source.fill(QColor(255,0,0,128));
    for(int yy=0;yy<40;++yy)for(int xx=40;xx<80;++xx)source.setPixelColor(xx,yy,QColor(0,0,255,255));
    const auto sourceFile=dir.filePath("original.png");check(source.save(sourceFile),"standalone image source");
    QFile originalFile(sourceFile);originalFile.open(QIODevice::ReadOnly);const auto beforeBytes=originalFile.readAll();originalFile.close();
    PhotoSettings settings;settings.left=50;settings.quarterTurns=1;settings.adjust.gray=true;
    const auto rendered=processPhoto(source,settings);
    check(rendered.size()==QSize(40,40)&&qAbs(rendered.pixelColor(10,10).red()-29)<=1,"standalone crop rotate grayscale");
    ImagePage imagePage;imagePage.resize(1100,700);imagePage.show();app.processEvents();
    check(imagePage.openFile(sourceFile),"open standalone image workspace");
    check(imagePage.apply(settings)&&imagePage.settings().key()==settings.key(),"apply image history");
    check(imagePage.undo()&&imagePage.settings().key()==PhotoSettings{}.key(),"standalone image undo");
    check(imagePage.redo()&&imagePage.settings().key()==settings.key(),"standalone image redo");
    const auto pngPath=dir.filePath("edited.png");
    check(imagePage.exportTo(pngPath,QSize(32,24),"png"),"export resized PNG");
    const QImage png(pngPath);
    check(png.size()==QSize(32,24)&&qAbs(png.pixelColor(8,8).red()-29)<=1,"export PNG exact dimensions and adjusted pixels");
    check(!imagePage.exportTo(sourceFile,QSize(40,40),"png"),"refuse overwriting source image");
    originalFile.open(QIODevice::ReadOnly);check(originalFile.readAll()==beforeBytes,"original file byte-identical");
    if(QImageWriter::supportedImageFormats().contains("jpeg")){
        const auto jpg=dir.filePath("edited.jpg");
        check(imagePage.exportTo(jpg,QSize(20,20),"jpeg",90)&&QImage(jpg).size()==QSize(20,20),"export JPEG with selected dimensions");
    }
    check(!imagePage.exportTo(dir.filePath("huge.png"),QSize(8192,8192),"png"),"reject excessive image allocation");
    check(!imagePage.grab().isNull(),"standalone image workspace rendered");
    // Event-loop driven test: a busy UI must never create hidden workspaces.
    bool ready=false;int warmed=0;
    shell::IdleWarmup warmer(&app,[&]{return ready;},[&]{return ++warmed==3;},35,25);
    auto pump=[](int ms){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();};
    pump(100);check(warmed==0,"warmup waits while workspace is busy");
    ready=true;
    QObject inputTarget;QEvent input(QEvent::MouseMove);QApplication::sendEvent(&inputTarget,&input);
    pump(10);check(warmed==0,"warmup defers after user input");
    pump(250);check(warmed==3&&warmer.finished(),"warmup completes one step per idle slice");
    pump(100);check(warmed==3,"warmup timer stops after completing all work");
    Node oval;oval.bounds={0,0,200,100};oval.kind="ellipse";
    const QPointF endpoint=linkAnchor(oval,QPointF(200,100));
    const QPointF local=endpoint-oval.bounds.center();
    check(qAbs(local.x()*local.x()/10000.+local.y()*local.y()/2500.-1.)<1e-8,"ellipse link anchors on actual outline");
    oval.kind="diamond";const QPointF diamond=linkAnchor(oval,QPointF(200,100))-oval.bounds.center();
    check(qAbs(qAbs(diamond.x())/100.+qAbs(diamond.y())/50.-1.)<1e-8,"diamond link anchors on actual outline");
    Document distributeDoc;
    for(int i=0;i<3;++i){Node n;n.id=distributeDoc.nextId++;n.bounds={qreal(i==0?10:i==1?100:500),qreal(100+i*50),qreal(60+i*20),80};distributeDoc.nodes.append(n);}
    DesignPage distributePage;distributePage.resize(1100,700);distributePage.show();app.processEvents();
    check(distributePage.openDocument(distributeDoc,QString()),"open distribution fixture");
    auto* distView=distributePage.findChild<QGraphicsView*>();
    for(auto* raw:distView->scene()->items())if(auto* i=dynamic_cast<Item*>(raw))i->setSelected(true);
    QPushButton* distributeButton=nullptr;for(auto* b:distributePage.findChildren<QPushButton*>())if(b->text()==QString::fromUtf8("Phân bố đều ngang"))distributeButton=b;
    check(distributeButton&&distributeButton->isEnabled(),"three selected shapes expose distribution tool");
    if(distributeButton)distributeButton->click();
    QMap<int,QRectF> distributed;
    for(auto* raw:distView->scene()->items())if(auto* i=dynamic_cast<Item*>(raw))distributed.insert(i->node.id,QRectF(i->pos(),i->node.bounds.size()));
    check(distributed.size()==3&&qAbs((distributed[2].left()-distributed[1].right())-(distributed[3].left()-distributed[2].right()))<.01&&distributed[1].left()==10&&distributed[3].left()==500,"equal gaps preserve outer endpoints and different widths");
    Document groupDoc;Node ga,gb;ga.id=groupDoc.nextId++;gb.id=groupDoc.nextId++;
    ga.bounds={100,120,100,80};gb.bounds={300,120,100,80};groupDoc.nodes={ga,gb};
    DesignPage groupPage;groupPage.resize(1100,700);groupPage.show();app.processEvents();
    check(groupPage.openDocument(groupDoc,QString()),"open grouping fixture");
    // Canvas has no Q_OBJECT: locate via the base class and verify actual type.
    auto* groupView=dynamic_cast<Canvas*>(groupPage.findChild<QGraphicsView*>());
    auto groupItems=[&]{QMap<int,Item*> map;for(auto* raw:groupView->scene()->items())if(auto* i=dynamic_cast<Item*>(raw))map.insert(i->node.id,i);return map;};
    auto nodes=groupItems();for(auto* i:nodes)i->setSelected(true);
    auto clickGroup=[&](const QString& name){for(auto* b:groupPage.findChildren<QPushButton*>())if(b->text()==name){if(!b->isEnabled())return false;b->click();app.processEvents();return true;}return false;};
    check(clickGroup(QStringLiteral("Nhóm đối tượng")),"group real selected shapes");
    nodes=groupItems();check(nodes[ga.id]->node.group>0&&nodes[ga.id]->node.group==nodes[gb.id]->node.group,"group ID assigned to both shapes");
    Document grouped=groupDoc;grouped.nodes[0]=nodes[ga.id]->node;grouped.nodes[1]=nodes[gb.id]->node;grouped.nextId=grouped.nodes[0].group+1;
    Document decoded;check(decode(encode(grouped),&decoded)&&decoded.nodes[0].group==grouped.nodes[0].group,"persist grouping through roundtrip");
    auto singleton=grouped;singleton.nodes[1].group=0;check(!valid(singleton),"reject incomplete group");
    groupView->scene()->clearSelection();app.processEvents();
    const QPoint startGroup=groupView->mapFromScene(nodes[ga.id]->mapToScene(QPointF(40,30)));
    const QPoint endGroup=groupView->mapFromScene(nodes[ga.id]->mapToScene(QPointF(100,60)));
    auto sendGroup=[&](QEvent::Type type,QPoint pos,Qt::MouseButton button,Qt::MouseButtons buttons){
        QMouseEvent ev(type,QPointF(pos),QPointF(groupView->viewport()->mapToGlobal(pos)),button,buttons,Qt::NoModifier);
        QApplication::sendEvent(groupView->viewport(),&ev);app.processEvents();
    };
    sendGroup(QEvent::MouseButtonPress,startGroup,Qt::LeftButton,Qt::LeftButton);
    check(groupView->scene()->selectedItems().size()==2,"click group member selects entire group");
    sendGroup(QEvent::MouseMove,endGroup,Qt::NoButton,Qt::LeftButton);
    sendGroup(QEvent::MouseButtonRelease,endGroup,Qt::LeftButton,Qt::NoButton);
    nodes=groupItems();check(nodes[ga.id]->pos().x()>150&&QLineF(nodes[gb.id]->pos()-nodes[ga.id]->pos(),QPointF(200,0)).length()<.01,"drag group preserves relative position");
    check(clickGroup(QStringLiteral("Bỏ nhóm")),"ungroup real selected shapes");
    nodes=groupItems();check(!nodes[ga.id]->node.group&&!nodes[gb.id]->node.group,"ungroup preserves individual nodes");
    check(clickGroup(QString::fromUtf8("↶")),"undo ungroup");
    nodes=groupItems();check(nodes[ga.id]->node.group>0&&nodes[ga.id]->node.group==nodes[gb.id]->node.group,"undo restores group membership");
    DesignPage snapPage;snapPage.resize(1100,700);snapPage.show();app.processEvents();
    check(snapPage.openDocument(groupDoc,QString()),"open smart alignment fixture");
    auto* snapView=dynamic_cast<Canvas*>(snapPage.findChild<QGraphicsView*>());
    Item* moving=nullptr;for(auto* raw:snapView->scene()->items())if(auto* i=dynamic_cast<Item*>(raw);i&&i->node.id==ga.id)moving=i;
    if(moving){
        moving->setSelected(true);moving->setPos(102,123);moving->snapMoved(moving);
        check(qAbs(moving->pos().y()-120)<.01&&!snapView->guides.isEmpty(),"smart snap matches nearby horizontal edge and draws guide");
        for(auto* b:snapPage.findChildren<QCheckBox*>())if(b->text()==QStringLiteral("Căn thông minh"))b->setChecked(false);
        moving->setPos(102,123);moving->snapMoved(moving);
        check(moving->pos()==QPointF(102,123)&&snapView->guides.isEmpty(),"disabled snap preserves free movement");
    }else check(false,"smart alignment fixture item exists");
    DesignPage layerPage;layerPage.resize(1100,700);layerPage.show();app.processEvents();
    check(layerPage.openDocument(grouped,QString()),"open grouped layer fixture");
    auto* layerList=layerPage.findChild<QListWidget*>("DesignLayers");
    auto* layerView=layerPage.findChild<QGraphicsView*>();
    check(layerList&&layerList->count()==2&&layerList->item(0)->data(Qt::UserRole).toInt()==gb.id,"layer navigator top-to-bottom order");
    auto clickLock=[&](const QString& label){for(auto* b:layerPage.findChildren<QPushButton*>())if(b->text()==label&&b->isEnabled()){b->click();app.processEvents();return true;}return false;};
    if(layerList){
        layerList->setCurrentRow(0);app.processEvents();
        check(layerView->scene()->selectedItems().size()==2,"layer selection expands group");
        check(clickLock(QStringLiteral("Khóa")),"lock group from layer navigator");
        bool locked=true;int count=0;Document lockedDoc=grouped;
        for(auto* raw:layerView->scene()->items())if(auto* i=dynamic_cast<Item*>(raw)){
            ++count;locked=locked&&i->node.locked&&!i->flags().testFlag(QGraphicsItem::ItemIsMovable)&&!i->flags().testFlag(QGraphicsItem::ItemIsSelectable);
            i->setSelected(true);for(auto& n:lockedDoc.nodes)if(n.id==i->node.id)n=i->node;
        }
        check(count==2&&locked&&layerView->scene()->selectedItems().isEmpty(),"locked group cannot be selected or dragged");
        Document savedLock;
        check(decode(encode(lockedDoc),&savedLock)&&savedLock.nodes[0].locked&&savedLock.nodes[1].locked,"persist group lock in design file");
        auto inconsistent=lockedDoc;inconsistent.nodes[0].locked=false;check(!valid(inconsistent),"reject inconsistent group locks");
        check(clickLock(QStringLiteral("Mở khóa"))&&layerView->scene()->selectedItems().size()==2,"unlock group restores canvas selection");
        bool unlocked=true;for(auto* raw:layerView->scene()->items())if(auto* i=dynamic_cast<Item*>(raw))unlocked=unlocked&&!i->node.locked&&i->flags().testFlag(QGraphicsItem::ItemIsMovable);
        check(unlocked,"unlock restores movable objects");
        check(clickLock(QString::fromUtf8("↶")),"undo unlock");
        bool restored=true;for(auto* raw:layerView->scene()->items())if(auto* i=dynamic_cast<Item*>(raw))restored=restored&&i->node.locked;
        check(restored,"undo restores locked state");
    }
    Document typographyDoc;Node typed;typed.id=typographyDoc.nextId++;typed.kind="text";
    typed.bounds={40,40,520,190};typed.text=QStringLiteral("Thiết kế tiếng Việt");typed.font=34;
    typographyDoc.nodes.append(typed);
    const auto plain=renderDocument(typographyDoc);
    auto styledDoc=typographyDoc;auto& styled=styledDoc.nodes[0];
    styled.fontFamily=QApplication::font().family();styled.bold=true;styled.italic=true;styled.underline=true;
    styled.textAlign=0;styled.verticalAlign=0;styled.letterSpacing=3;styled.textShadow=true;
    Document typeCopy;
    check(decode(encode(styledDoc),&typeCopy)&&typeCopy.nodes[0].fontFamily==styled.fontFamily&&
        typeCopy.nodes[0].bold&&typeCopy.nodes[0].italic&&typeCopy.nodes[0].underline&&typeCopy.nodes[0].textShadow&&
        typeCopy.nodes[0].textAlign==0&&typeCopy.nodes[0].verticalAlign==0&&typeCopy.nodes[0].letterSpacing==3,"typography roundtrip");
    check(!plain.isNull()&&renderDocument(styledDoc)!=plain,"styled text changes actual rendering");
    auto invalidType=styledDoc;invalidType.nodes[0].letterSpacing=21;check(!valid(invalidType),"reject out of range text spacing");
    DesignPage typePage;typePage.resize(1200,800);typePage.show();app.processEvents();
    check(typePage.openDocument(typographyDoc,QString()),"open typography fixture");
    auto* tv=typePage.findChild<QGraphicsView*>();
    for(auto* raw:tv->scene()->items())if(auto* item=dynamic_cast<Item*>(raw))item->setSelected(true);
    app.processEvents();
    auto* fontFamily=typePage.findChild<QFontComboBox*>("DesignFontFamily");
    check(fontFamily&&fontFamily->isVisible(),"font control visible for selected text");
    QPushButton* applyType=nullptr;
    for(auto* b:typePage.findChildren<QPushButton*>()){
        if(b->text()==QStringLiteral("B")&&b->isCheckable())b->setChecked(true);
        if(b->text()==QStringLiteral("I")&&b->isCheckable())b->setChecked(true);
        if(b->text()==QStringLiteral("Áp dụng thuộc tính"))applyType=b;
    }
    if(applyType)applyType->click();app.processEvents();
    bool styleApplied=false;for(auto* raw:tv->scene()->items())if(auto* item=dynamic_cast<Item*>(raw))styleApplied=item->node.bold&&item->node.italic;
    check(styleApplied,"apply bold and italic via actual inspector");
    QDir batchDir(dir.path());check(batchDir.mkdir("batch"),"create batch output directory");batchDir.cd("batch");
    const auto batchSource=dir.filePath("batch-input.png");
    QImage batchFixture(400,200,QImage::Format_ARGB32);batchFixture.fill(QColor(100,150,200,128));
    check(batchFixture.save(batchSource),"create batch source image");
    QFile batchOriginal(batchSource);batchOriginal.open(QIODevice::ReadOnly);const auto batchBytes=batchOriginal.readAll();batchOriginal.close();
    BatchOptions batchOpt;batchOpt.format="png";batchOpt.limit=QSize(100,100);
    const auto occupiedPath=batchDir.filePath("batch-input-edited.png");
    QFile occupied(occupiedPath);
    const QByteArray existingBytes("existing unrelated file");
    check(occupied.open(QIODevice::WriteOnly|QIODevice::NewOnly),"create pre-existing batch destination");
    check(occupied.write(existingBytes)==existingBytes.size(),"write existing destination sentinel");
    occupied.close();
    const auto firstBatch=convertBatchPhoto(batchSource,batchDir,batchOpt);
    check(firstBatch.output!=occupiedPath,"batch never chooses occupied destination");
    check(occupied.open(QIODevice::ReadOnly)&&occupied.readAll()==existingBytes,"batch leaves occupied destination unchanged");
    occupied.close();
    check(firstBatch.error.isEmpty()&&firstBatch.size==QSize(100,50)&&QImage(firstBatch.output).size()==QSize(100,50),"batch preserves aspect ratio inside size limit");
    const auto secondBatch=convertBatchPhoto(batchSource,batchDir,batchOpt);
    check(secondBatch.error.isEmpty()&&secondBatch.output!=firstBatch.output&&QFileInfo::exists(firstBatch.output),"batch collision creates separate file");
    batchOpt.limit=QSize(800,800);
    const auto noUpscale=convertBatchPhoto(batchSource,batchDir,batchOpt);
    check(noUpscale.error.isEmpty()&&noUpscale.size==QSize(400,200),"batch default does not upscale");
    batchOpt.allowUpscale=true;batchOpt.settings.quarterTurns=1;batchOpt.settings.adjust.gray=true;
    const auto transformed=convertBatchPhoto(batchSource,batchDir,batchOpt);
    const QImage outputBatch(transformed.output);const auto color=outputBatch.pixelColor(0,0);
    check(transformed.error.isEmpty()&&outputBatch.size()==QSize(400,800)&&color.red()==color.green()&&color.green()==color.blue()&&color.alpha()==128,"batch applies shared rotation and color settings");
    const auto invalidBatch=convertBatchPhoto(dir.filePath("not-an-image.png"),batchDir,batchOpt);
    check(!invalidBatch.error.isEmpty()&&invalidBatch.output.isEmpty(),"batch reports unreadable input");
    batchOpt.limit=QSize(9000,9000);
    check(!convertBatchPhoto(batchSource,batchDir,batchOpt).error.isEmpty(),"batch rejects excessive dimensions");
    batchOriginal.open(QIODevice::ReadOnly);check(batchOriginal.readAll()==batchBytes,"batch leaves original bytes unchanged");
    Document graph;graph.diagram=true;
    for(int i=0;i<4;++i){Node n;n.id=graph.nextId++;n.bounds={30,30,120,80};n.rotation=i==2?25:0;graph.nodes.append(n);}
    graph.links={{1,2,QColor("#315B98"),1},{1,3,QColor("#315B98"),2},{2,4,QColor("#315B98"),1},{3,4,QColor("#315B98"),0}};
    check(layoutDiagram(graph)&&graph.nodes[0].bounds.center().x()<graph.nodes[1].bounds.center().x()&&graph.nodes[1].bounds.center().x()<graph.nodes[3].bounds.center().x(),"auto layout respects directed ranks");
    check(graph.nodes[1].bounds.center().x()==graph.nodes[2].bounds.center().x()&&!graph.nodes[1].bounds.intersects(graph.nodes[2].bounds),"layout separates parallel branches");
    Document graphCopy;check(decode(encode(graph),&graphCopy)&&graphCopy.links==graph.links,"connector routes roundtrip");
    const auto straight=linkPath(graph.nodes[0],graph.nodes[1],0),orthogonal=linkPath(graph.nodes[0],graph.nodes[1],1),curved=linkPath(graph.nodes[0],graph.nodes[1],2);
    check(straight!=orthogonal&&orthogonal!=curved,"three actual connector paths");
    bool axisAligned=true;for(int i=1;i<4&&i<orthogonal.elementCount();++i){
        const auto a=orthogonal.elementAt(i-1),b=orthogonal.elementAt(i);
        if(!b.isMoveTo()&&qAbs(a.x-b.x)>.001&&qAbs(a.y-b.y)>.001)axisAligned=false;
    }
    check(axisAligned,"orthogonal route uses axis aligned segments");
    auto cycle=graph;cycle.links.append({4,1,QColor("#315B98"),0});const auto cycleBefore=encode(cycle);
    check(!layoutDiagram(cycle)&&encode(cycle)==cycleBefore,"cyclic layout refused without mutation");
    auto lockedGraph=graph;lockedGraph.nodes[0].locked=true;
    check(!layoutDiagram(lockedGraph),"auto layout respects locked objects");
    DesignPage graphPage;graphPage.resize(1200,800);graphPage.show();app.processEvents();
    check(graphPage.openDocument(graph,QString()),"open routed diagram in real workspace");
    QPushButton* layoutButton=nullptr;for(auto* b:graphPage.findChildren<QPushButton*>())if(b->text()==QStringLiteral("Tự bố trí sơ đồ"))layoutButton=b;
    check(layoutButton&&layoutButton->isVisible()&&layoutButton->isEnabled(),"diagram auto layout command available");
    if(layoutButton)layoutButton->click();
    check(!graphPage.grab().isNull(),"routed layout renders in workspace");
    Document effectDoc;effectDoc.page=QSize(320,240);
    Node effectNode;effectNode.id=effectDoc.nextId++;effectNode.bounds=QRectF(40,30,200,120);
    effectNode.fill=QColor("#FF0000");effectNode.fillEnd=QColor("#0000FF");effectNode.gradient=true;effectNode.gradientAngle=0;
    effectNode.strokeWidth=0;effectNode.cornerRadius=0;effectNode.shapeShadow=true;effectNode.shadowOffset=18;
    effectNode.shadowColor=QColor("#222222");effectDoc.nodes.append(effectNode);
    Document effectCopy;check(decode(encode(effectDoc),&effectCopy)&&effectCopy.nodes[0].gradient&&effectCopy.nodes[0].fillEnd==effectNode.fillEnd&&
        effectCopy.nodes[0].shapeShadow&&effectCopy.nodes[0].shadowOffset==18&&effectCopy.nodes[0].strokeWidth==0,"shape effects persist through roundtrip");
    const auto effectImage=renderDocument(effectDoc);
    check(!effectImage.isNull()&&effectImage.pixelColor(60,80).red()>effectImage.pixelColor(60,80).blue()&&
        effectImage.pixelColor(220,80).blue()>effectImage.pixelColor(220,80).red(),"gradient renders two ends correctly");
    check(effectImage.pixelColor(250,90)==effectNode.shadowColor,"shadow renders beyond object geometry");
    auto roundedDoc=effectDoc;roundedDoc.nodes[0].cornerRadius=45;
    check(renderDocument(roundedDoc).pixelColor(41,31)==effectDoc.background,"rounded corner clips fill");
    auto invalidEffect=effectDoc;invalidEffect.nodes[0].strokeWidth=41;check(!valid(invalidEffect),"reject excessive outline width");
    Item effectItem(effectNode);
    check(effectItem.boundingRect().contains(QPointF(217,137))&&effectItem.transformOriginPoint()==QPointF(100,60),"paint bounds include shadow without shifting rotation origin");
    DesignPage effectsPage;effectsPage.resize(1200,800);effectsPage.show();app.processEvents();
    check(effectsPage.openDocument(effectDoc,QString()),"open styled shape workspace");
    auto* effectView=effectsPage.findChild<QGraphicsView*>();
    for(auto* raw:effectView->scene()->items())if(auto* i=dynamic_cast<Item*>(raw))i->setSelected(true);
    QPushButton* effectsButton=nullptr;for(auto* button:effectsPage.findChildren<QPushButton*>())if(button->text()==QStringLiteral("Hiệu ứng hình…"))effectsButton=button;
    check(effectsButton&&effectsButton->isVisible()&&effectsButton->isEnabled(),"contextual shape effect editor available");
    check(!effectsPage.grab().isNull(),"styled shape workspace paints");
    check(writePdf(effectDoc,dir.filePath("shape-effects.pdf")),"export styled shape PDF");
    QImage cropFixture(400,200,QImage::Format_RGB32);cropFixture.fill(Qt::red);
    {QPainter p(&cropFixture);p.fillRect(QRect(100,50,200,100),Qt::blue);}
    CropCanvas cropCanvas(cropFixture,PhotoSettings{});cropCanvas.resize(600,400);cropCanvas.show();app.processEvents();
    const auto cropArea=cropCanvas.imageRect();
    auto cropPoint=[&](double x,double y){return QPointF(cropArea.left()+cropArea.width()*x,cropArea.top()+cropArea.height()*y);};
    auto sendCrop=[&](QEvent::Type type,QPointF p,Qt::MouseButton button,Qt::MouseButtons buttons){
        QMouseEvent event(type,p,QPointF(cropCanvas.mapToGlobal(p.toPoint())),button,buttons,Qt::NoModifier);
        QApplication::sendEvent(&cropCanvas,&event);
    };
    sendCrop(QEvent::MouseButtonPress,cropPoint(.25,.25),Qt::LeftButton,Qt::LeftButton);
    sendCrop(QEvent::MouseMove,cropPoint(.75,.75),Qt::NoButton,Qt::LeftButton);
    sendCrop(QEvent::MouseButtonRelease,cropPoint(.75,.75),Qt::LeftButton,Qt::NoButton);
    check(cropCanvas.selection()==QRect(25,25,50,50),"mouse crop maps through letterboxed image coordinates");
    const auto selectedCrop=cropCanvas.selection();PhotoSettings cropSettings;
    cropSettings.left=selectedCrop.x();cropSettings.top=selectedCrop.y();cropSettings.right=100-selectedCrop.x()-selectedCrop.width();cropSettings.bottom=100-selectedCrop.y()-selectedCrop.height();
    const auto cropped=processPhoto(cropFixture,cropSettings);
    check(cropped.size()==QSize(200,100)&&cropped.pixelColor(0,0)==QColor(Qt::blue)&&cropFixture.pixelColor(0,0)==QColor(Qt::red),"selected crop produces exact pixels and preserves original");
    sendCrop(QEvent::MouseButtonPress,cropPoint(.75,.75),Qt::LeftButton,Qt::LeftButton);
    sendCrop(QEvent::MouseButtonRelease,cropPoint(.25,.25),Qt::LeftButton,Qt::NoButton);
    check(cropCanvas.selection()==selectedCrop,"reverse drag produces same crop");
    sendCrop(QEvent::MouseButtonPress,cropPoint(.5,.5),Qt::LeftButton,Qt::LeftButton);
    sendCrop(QEvent::MouseButtonRelease,cropPoint(1.5,1.5),Qt::LeftButton,Qt::NoButton);
    check(cropCanvas.selection()==QRect(50,50,50,50),"crop drag clamps to image edges");
    cropCanvas.reset();check(cropCanvas.selection()==QRect(0,0,100,100),"reset crop restores full image");
    check(!cropCanvas.grab().isNull(),"crop overlay renders");
    QImage markSource(400,200,QImage::Format_RGB32);markSource.fill(Qt::black);
    PhotoSettings marked;marked.watermark.text=QStringLiteral("Dũng Office");marked.watermark.scale=15;marked.watermark.opacity=100;
    marked.watermark.position=8;
    const auto markedImage=processPhoto(markSource,marked);
    check(!markedImage.isNull()&&markedImage!=markSource,"watermark changes actual image pixels");
    check(markSource.pixelColor(399,199)==QColor(Qt::black)&&processPhoto(markSource,PhotoSettings{})==markSource.convertToFormat(processPhoto(markSource,PhotoSettings{}).format()),"watermark preserves source");
    auto invisibleMark=marked;invisibleMark.watermark.opacity=0;
    check(processPhoto(markSource,invisibleMark)==processPhoto(markSource,PhotoSettings{}),"zero opacity watermark leaves pixels unchanged");
    auto topMark=marked;topMark.watermark.position=0;
    const auto topImage=processPhoto(markSource,topMark);
    auto brightCount=[](const QImage& image,int y0,int y1){int n=0;for(int y=y0;y<y1;++y)for(int x=0;x<image.width();++x)if(image.pixelColor(x,y).red()>32)++n;return n;};
    check(brightCount(markedImage,0,100)==0&&brightCount(markedImage,100,200)>0&&brightCount(topImage,0,100)>0&&brightCount(topImage,100,200)==0,"watermark anchor changes rendered position");
    auto invalidMark=marked;invalidMark.watermark.scale=31;
    check(!invalidMark.valid()&&processPhoto(markSource,invalidMark).isNull(),"reject invalid watermark settings");
    const auto markPath=dir.filePath("marked.png");
    check(exportPhoto(markSource,marked,QSize(200,100),markPath,"png",90)&&QImage(markPath).size()==QSize(200,100)&&brightCount(QImage(markPath),50,100)>0,"watermark rendered at final export size");
    BatchOptions markBatch;markBatch.format="png";markBatch.limit=QSize(200,100);markBatch.settings=marked;
    const auto batchMarkSource=dir.filePath("mark-source.png");markSource.save(batchMarkSource);
    const auto batchMarked=convertBatchPhoto(batchMarkSource,batchDir,markBatch);
    check(batchMarked.error.isEmpty()&&brightCount(QImage(batchMarked.output),50,100)>0&&QImage(batchMarkSource).pixelColor(20,20)==QColor(Qt::black),"batch watermark writes new image and preserves source");
    Document editDoc;Node editNode;editNode.id=editDoc.nextId++;editNode.kind="text";editNode.bounds={120,100,300,100};editNode.text=QStringLiteral("Nội dung cũ");editNode.bold=true;editDoc.nodes.append(editNode);
    DesignPage canvasEditPage;canvasEditPage.resize(1200,800);canvasEditPage.show();app.processEvents();
    check(canvasEditPage.openDocument(editDoc,QString()),"open canvas text editing fixture");
    auto* editView=dynamic_cast<Canvas*>(canvasEditPage.findChild<QGraphicsView*>());
    auto findEditItem=[&]()->Item*{for(auto* raw:editView->scene()->items())if(auto* i=dynamic_cast<Item*>(raw))return i;return nullptr;};
    auto sendEdit=[&](bool accept){
        bool opened=false;QTimer timer;timer.setSingleShot(true);
        QObject::connect(&timer,&QTimer::timeout,&canvasEditPage,[&]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());if(!dialog)return;
            auto* field=dialog->findChild<QTextEdit*>("DesignCanvasTextEditor");
            opened=dialog->objectName()=="DesignCanvasTextDialog"&&field;
            if(field)field->setPlainText(QStringLiteral("Nội dung mới\nDòng thứ hai"));
            if(accept&&opened)dialog->accept();else dialog->reject();
        });
        auto* item=findEditItem();const QPoint pos=editView->mapFromScene(item->mapToScene(QPointF(60,40)));
        timer.start(25);
        QMouseEvent ev(QEvent::MouseButtonDblClick,QPointF(pos),QPointF(editView->viewport()->mapToGlobal(pos)),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(editView->viewport(),&ev);timer.stop();return opened;
    };
    check(sendEdit(false)&&findEditItem()->node.text==editNode.text,"double click opens canvas editor and cancel preserves content");
    check(sendEdit(true)&&findEditItem()->node.text==QStringLiteral("Nội dung mới\nDòng thứ hai")&&findEditItem()->node.bold&&findEditItem()->node.bounds==editNode.bounds,"double click edit commits multiline text without changing typography or geometry");
    for(auto* b:canvasEditPage.findChildren<QPushButton*>())if(b->text()==QStringLiteral("↶")&&b->isEnabled()){b->click();break;}
    check(findEditItem()->node.text==editNode.text,"undo canvas text edit restores original text");
    QImage logoFixture(40,20,QImage::Format_ARGB32_Premultiplied);logoFixture.fill(Qt::transparent);
    {QPainter p(&logoFixture);p.fillRect(QRect(10,0,20,20),Qt::red);}
    PhotoSettings logoSettings;logoSettings.watermark.logo=logoFixture;logoSettings.watermark.scale=20;
    logoSettings.watermark.position=4;logoSettings.watermark.opacity=50;
    QImage logoBase(400,200,QImage::Format_RGB32);logoBase.fill(Qt::black);
    const auto logoOutput=processPhoto(logoBase,logoSettings);
    check(!logoOutput.isNull()&&logoOutput.pixelColor(200,100).red()>110&&logoOutput.pixelColor(200,100).red()<145&&logoOutput.pixelColor(182,100)==QColor(Qt::black),"logo watermark respects alpha and opacity");
    const auto logoKey=logoSettings.key();auto otherLogo=logoSettings;otherLogo.watermark.logo.fill(Qt::green);
    check(otherLogo.key()!=logoKey&&logoSettings.watermark.logo.pixelColor(20,10)==QColor(Qt::red),"watermark history identity and shared original logo");
    auto excessiveLogo=logoSettings;excessiveLogo.watermark.logo=QImage(1025,10,QImage::Format_RGB32);
    check(!excessiveLogo.valid(),"reject oversized watermark logo");
    const auto logoPath=dir.filePath("logo-marked.png");
    check(exportPhoto(logoBase,logoSettings,QSize(200,100),logoPath,"png",90)&&QImage(logoPath).pixelColor(100,50).red()>110,"logo positioned relative to final output");
    BatchOptions logoBatch;logoBatch.format="png";logoBatch.limit=QSize(200,100);logoBatch.settings=logoSettings;
    const auto logoBatchResult=convertBatchPhoto(batchMarkSource,batchDir,logoBatch);
    check(logoBatchResult.error.isEmpty()&&QImage(logoBatchResult.output).pixelColor(100,50).red()>110,"batch logo watermark");
    Document opacityDoc;opacityDoc.page=QSize(320,240);
    Node alphaNode;alphaNode.id=opacityDoc.nextId++;alphaNode.bounds=QRectF(40,30,200,120);alphaNode.fill=Qt::red;alphaNode.strokeWidth=0;alphaNode.opacity=50;opacityDoc.nodes.append(alphaNode);
    const auto alphaImage=renderDocument(opacityDoc);const auto alphaPixel=alphaImage.pixelColor(100,80);
    check(alphaPixel.red()==255&&alphaPixel.green()>110&&alphaPixel.green()<145,"object opacity blends with page");
    Document alphaCopy;check(decode(encode(opacityDoc),&alphaCopy)&&alphaCopy.nodes[0].opacity==50,"object opacity persisted");
    auto hidden=opacityDoc;hidden.nodes[0].opacity=0;check(renderDocument(hidden).pixelColor(100,80)==hidden.background,"zero opacity hides painted object");
    auto invalidAlpha=opacityDoc;invalidAlpha.nodes[0].opacity=101;check(!valid(invalidAlpha),"reject invalid object opacity");
    Document layersDoc;layersDoc.page=QSize(400,300);layersDoc.diagram=true;
    Node bottom;bottom.id=layersDoc.nextId++;bottom.bounds={30,40,90,80};bottom.layerName="Background";
    Node topLayer=bottom;topLayer.id=layersDoc.nextId++;topLayer.layerName="Foreground";topLayer.bounds.moveLeft(240);topLayer.hidden=true;
    layersDoc.nodes={bottom,topLayer};layersDoc.links.append({bottom.id,topLayer.id,QColor("#315B98"),0});
    Document layerCopy;check(decode(encode(layersDoc),&layerCopy)&&layerCopy.nodes[1].hidden&&layerCopy.nodes[1].layerName=="Foreground","layer name and visibility persist");
    const auto hiddenRender=renderDocument(layersDoc);
    check(hiddenRender.pixelColor(270,60)==layersDoc.background&&hiddenRender.pixelColor(180,80)==layersDoc.background,"hidden layer and incident connector excluded from render");
    auto hiddenLayout=layersDoc;check(!layoutDiagram(hiddenLayout),"auto layout preserves hidden layers");
    DesignPage layersPage;layersPage.resize(1200,800);layersPage.show();app.processEvents();
    check(layersPage.openDocument(layersDoc,QString()),"open named layers document");
    auto* namedLayerList=layersPage.findChild<QListWidget*>("DesignLayers");auto* searchLayers=layersPage.findChild<QLineEdit*>("DesignLayerSearch");
    auto* layerScene=layersPage.findChild<QGraphicsView*>()->scene();
    check(namedLayerList&&searchLayers&&namedLayerList->count()==2,"named layer controls available");
    if(namedLayerList&&searchLayers){
        searchLayers->setText("Background");
        check(namedLayerList->item(0)->isHidden()&&!namedLayerList->item(1)->isHidden(),"layer search filters list");
        searchLayers->clear();namedLayerList->setCurrentRow(0);
        QPushButton* showLayer=nullptr;for(auto* b:layersPage.findChildren<QPushButton*>())if(b->text()==QStringLiteral("Hiện"))showLayer=b;
        check(showLayer&&showLayer->isEnabled(),"hidden layer accessible from list");
        if(showLayer)showLayer->click();
        bool visible=false;for(auto* raw:layerScene->items())if(auto* i=dynamic_cast<Item*>(raw);i&&i->node.id==topLayer.id)visible=i->isVisible()&&!i->node.hidden;
        check(visible,"show layer restores canvas visibility");
        for(auto* b:layersPage.findChildren<QPushButton*>())if(b->text()==QStringLiteral("Xuống cuối")){b->click();break;}
        check(namedLayerList->item(0)->data(Qt::UserRole).toInt()==bottom.id,"move layer to bottom updates stacking order");
    }
    Document routingDoc;routingDoc.diagram=true;routingDoc.page=QSize(600,400);
    Node routingStart;routingStart.id=routingDoc.nextId++;routingStart.bounds={30,160,90,70};
    Node routingEnd=routingStart;routingEnd.id=routingDoc.nextId++;routingEnd.bounds.moveLeft(480);
    Node routingBlock=routingStart;routingBlock.id=routingDoc.nextId++;routingBlock.bounds={245,140,110,110};
    routingDoc.nodes={routingStart,routingEnd,routingBlock};routingDoc.links.append({routingStart.id,routingEnd.id,QColor("#315B98"),1});
    QVector<RouteObstacle> routingObstacles;for(const auto& n:routingDoc.nodes)routingObstacles.append(routeObstacle(n));
    const QRectF routingPage(0,0,600,400);
    const auto directRoute=linkPath(routingStart,routingEnd,1);
    const auto bypassRoute=routedLink(routingStart,routingEnd,1,routingObstacles,routingPage);
    check(bypassRoute!=directRoute&&routingPage.contains(bypassRoute.boundingRect()),"obstacle route detours inside page");
    QPainterPath routingBox;routingBox.addRect(routingBlock.bounds);
    check(!bypassRoute.intersects(routingBox),"orthogonal detour avoids intervening object");
    routingObstacles.removeLast();
    check(routedLink(routingStart,routingEnd,1,routingObstacles,routingPage)==directRoute,"unblocked connector keeps direct route");
    check(routedLink(routingStart,routingEnd,2,routingObstacles,routingPage)==linkPath(routingStart,routingEnd,2),"curved connector unaffected by orthogonal routing");
    check(!renderDocument(routingDoc).isNull(),"obstacle routing renders in design export");
    QImage officeDesign;
    canvasEditPage.setOfficeImageTarget([&](const QImage& img){officeDesign=img;});
    auto* designSend=canvasEditPage.findChild<QPushButton*>("DesignSendOffice");
    check(designSend&&designSend->isEnabled(),"design Office transfer command enabled");
    if(designSend)designSend->click();
    check(!officeDesign.isNull()&&officeDesign.size()==editDoc.page,"design transfers rendered document without UI chrome");
    QImage officePhoto;
    imagePage.setOfficeImageTarget([&](const QImage& img){officePhoto=img;});
    auto* photoSend=imagePage.findChild<QPushButton*>("ImageSendOffice");
    if(photoSend)photoSend->click();
    check(!officePhoto.isNull()&&officePhoto==imagePage.renderForOffice(),"photo transfer uses current edited image");
    QImage clipboardFixture(120,80,QImage::Format_ARGB32_Premultiplied);clipboardFixture.fill(QColor(10,90,180,128));
    QApplication::clipboard()->setImage(clipboardFixture);
    DesignPage clipboardDesign;clipboardDesign.resize(1100,700);clipboardDesign.show();app.processEvents();
    check(clipboardDesign.pasteClipboardImage(),"paste actual clipboard image into Design");
    auto* clipboardScene=clipboardDesign.findChild<QGraphicsView*>()->scene();
    bool clipboardNode=false;for(auto* raw:clipboardScene->items())if(auto* i=dynamic_cast<Item*>(raw))clipboardNode=i->node.kind=="image"&&i->node.image.size()==clipboardFixture.size()&&i->node.image.pixelColor(0,0).alpha()==128;
    check(clipboardNode,"Design clipboard preserves image dimensions and alpha");
    ImagePage clipboardPhoto;clipboardPhoto.resize(1100,700);clipboardPhoto.show();app.processEvents();
    check(clipboardPhoto.pasteClipboardImage()&&clipboardPhoto.renderForOffice().size()==clipboardFixture.size(),"open actual clipboard image in Image");
    check(clipboardPhoto.exportTo(dir.filePath("clipboard-export.png"),clipboardFixture.size(),"png",90),"clipboard image exports without a source path");
    QApplication::clipboard()->setText("not an image");
    check(!clipboardDesign.pasteClipboardImage()&&!clipboardPhoto.pasteClipboardImage(),"nonimage clipboard rejected");
    return fail?1:0;
}
