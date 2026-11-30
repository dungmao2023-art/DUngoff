// SPDX-License-Identifier: MPL-2.0
#include "../../app/src/design/DesignPage.h"
#include <QApplication>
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
        reopened.nodes[1].image.pixelColor(0,0)==QColor("#0B7F93"),"round-trip text geometry embedded image and mode");
    auto bad=d;bad.nodes[1].id=bad.nodes[0].id;
    check(!history.apply(bad)&&!valid(bad),"reject duplicate IDs");
    check(!decode(QByteArray("{\"format\":\"dung-design\",\"version\":99}"),&reopened),"reject unknown format");
    DesignPage page;page.resize(1100,700);page.show();app.processEvents();
    auto* view=page.findChild<QGraphicsView*>();check(view&&view->scene(),"real canvas initialized");
    auto click=[&](const QString& label){for(auto* b:page.findChildren<QPushButton*>())if(b->text()==label){b->click();app.processEvents();return true;}return false;};
    check(click(QString::fromUtf8("Văn bản")),"insert text through visible action");
    check(view&&view->scene()->items().size()==2,"text rendered as retained canvas item");
    check(click(QString::fromUtf8("Hình chữ nhật"))&&view&&view->scene()->items().size()==3,"insert shape through visible action");
    check(click(QString::fromUtf8("↶"))&&view&&view->scene()->items().size()==2,"undo actual canvas edit");
    check(click(QString::fromUtf8("↷"))&&view&&view->scene()->items().size()==3,"redo actual canvas edit");
    const auto screenshot=page.grab();check(!screenshot.isNull(),"render workspace");
    return fail?1:0;
}
