// SPDX-License-Identifier: MPL-2.0
// Mọi nút trên mọi ribbon (Word/Excel/PowerPoint/PDF, thường và chỉ-đọc) đều có icon hợp lệ. QT_QPA_PLATFORM=offscreen.
#include "Icons.h"
#include "../../app/src/Ribbon.h"
#include "../../app/src/ppt/PptIntentContext.h"
#include "../../app/src/shell/SelectionContext.h"
#include "../../app/src/shell/InspectorLayout.h"

#include <QApplication>
#include <QToolButton>
#include <QComboBox>
#include <QEvent>
#include <QTabBar>
#include <QStackedWidget>
#include <QMenu>
#include <QAction>
#include <QScrollArea>
#include <QScrollBar>
#include "../../app/src/Theme.h"
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    Ribbon r;
    r.setStyleSheet(theme::styleSheet());
    const QStringList ids = r.commandIds();
    printf("Số mã lệnh trên ribbon: %d\n", int(ids.size()));
    int fail = 0;
    const QString appId=QStringLiteral("com.sun.star.presentation.PresentationDocument ");
    const QPair<QString,int> contexts[]{
        {QStringLiteral("TextObject"),3},{QStringLiteral("DrawText"),3},
        {QStringLiteral("Graphic"),4},{QStringLiteral("Draw"),5},
        {QStringLiteral("DrawLine"),5},{QStringLiteral("MultiObject"),5},
        {QStringLiteral("Table"),9},{QStringLiteral("DrawPage"),7},
        {QStringLiteral("NotesPage"),-1},{QStringLiteral("MasterPage"),-1},
        {QStringLiteral("unknown"),-1}
    };
    for(const auto& entry:contexts)
        if(pptintent::categoryForContext(appId+entry.first)!=entry.second){
            printf("[LỖI] PPT selection context: %s\n",qPrintable(entry.first));++fail;
        }
    if(pptintent::categoryForContext(QStringLiteral("com.sun.star.text.TextDocument Graphic"))!=-1||
       pptintent::categoryForContext(QStringLiteral("100,200,300,400"))!=-1||
       pptintent::categoryForContext(QString())!=-1){
        printf("[LỖI] PPT must not infer object type from unrelated payload\n");++fail;
    }
    if(pptintent::recommendedCommands(3).first()!=QLatin1String("ppt.fontSize")||
       !pptintent::recommendedCommands(4).contains(QStringLiteral("category:1"))||
       !pptintent::recommendedCommands(7).contains(QStringLiteral("category:2"))||
       !pptintent::recommendedCommands(-1).isEmpty()){
        printf("[LOI] PPT contextual recommended tasks\n");++fail;
    }
    // Exercise the same selectors used by the actual Word and Excel panels.
    using WS=sidebar::WordSelection;
    using XS=sidebar::ExcelSelection;
    auto checkContext=[&](bool ok,const char* label){
        if(!ok){printf("[LOI] sidebar context: %s\n",label);++fail;}
    };
    const QString writer=QStringLiteral("com.sun.star.text.TextDocument ");
    checkContext(sidebar::wordSelection(writer+"Text")==WS::Text,"Word text");
    checkContext(sidebar::wordSelection(writer+"Graphic")==WS::Image,"Word image");
    checkContext(sidebar::wordSelection(writer+"Table")==WS::Table,"Word table");
    checkContext(sidebar::wordSelection(writer+"unknown")==WS::General,"Word unknown");
    checkContext(sidebar::wordSelection(QStringLiteral("com.sun.star.presentation.PresentationDocument Graphic"))==WS::General,"Ignore another app");
    const QRect cell(10,20,80,25), range(10,20,160,50), graphic(5,5,90,100);
    const QString calc=QStringLiteral("com.sun.star.sheet.SpreadsheetDocument ");
    checkContext(sidebar::excelSelection(calc+"Cell",{},cell,cell)==XS::Cell,"Excel single cell");
    checkContext(sidebar::excelSelection(calc+"Cell",{},cell,range)==XS::Range,"Excel range");
    checkContext(sidebar::excelSelection(calc+"Cell",graphic,cell,range)==XS::Object,"Excel graphic takes priority over stale range");
    checkContext(sidebar::excelSelection(calc+"Chart",graphic,cell,range)==XS::Chart,"Excel chart takes priority");
    checkContext(sidebar::excelSelection(QStringLiteral("com.sun.star.chart2.ChartDocument Chart"),{},cell,range)==XS::Chart,"Embedded chart");
    checkContext(sidebar::excelSelection(calc+"Cell",{},{},range)==XS::Cell,"Unverified range geometry");
    checkContext(sidebar::currentSelection(4,4,writer+"Table",writer+"Table"),"Current target");
    checkContext(!sidebar::currentSelection(4,5,writer+"Table",writer+"Table"),"Reject old target of same type");
    checkContext(!sidebar::currentSelection(4,4,writer+"Graphic",writer+"Text"),"Reject changed target type");
    checkContext(sidebar::confirmedChoice({"false","true","false"})==1,"Confirmed single format");
    checkContext(sidebar::confirmedChoice({"enabled","disabled",""})==-1,"Unknown format remains blank");
    checkContext(sidebar::confirmedChoice({"true","true","false"})==-1,"Contradictory format remains blank");
    checkContext(sidebar::confirmedChoice({})==-1,"No format state");
    int slotCursor=0;
    const auto a=sidebar::inspectorSlot(slotCursor,80,240),b=sidebar::inspectorSlot(slotCursor,180,240),c=sidebar::inspectorSlot(slotCursor,90,240),d=sidebar::inspectorSlot(slotCursor,90,240);
    checkContext(a.row==0&&a.column==0&&a.span==1&&b.row==1&&b.column==0&&b.span==2&&c.row==2&&c.column==0&&d.row==2&&d.column==1,"Long inspector label spans full row without overlap");
    QStringList unmapped, missing;
    for (const QString& id : ids) {
        const QString n = dung::ui::iconNameForCommand(id);
        if (n.isEmpty()) unmapped << id;
        else if (!dung::ui::hasIcon(n)) missing << id + QStringLiteral("->") + n;
    }
    if (ids.size() < 80) { printf("[LỖI]  ít mã lệnh bất thường (%d)\n", int(ids.size())); ++fail; }
    if (!unmapped.isEmpty()) { printf("[LỖI]  chưa có icon cho: %s\n", qPrintable(unmapped.join(QLatin1Char(' ')))); ++fail; }
    if (!missing.isEmpty()) { printf("[LỖI]  ánh xạ tới icon không tồn tại: %s\n", qPrintable(missing.join(QLatin1Char(' ')))); ++fail; }
    // Dựng thật từng ribbon và kiểm tra nút nào cũng có icon khác rỗng
    int built = 0, noIcon = 0;
    for (auto k : {dung::DocKind::Text, dung::DocKind::Spreadsheet, dung::DocKind::Presentation, dung::DocKind::Drawing}) {
        r.setKind(k, false);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        // Save appears in multiple ribbon tabs. Every instance must follow
        // state updates and a new document must not inherit disabled controls.
        QList<QToolButton*> saves;
        for(auto* button:r.findChildren<QToolButton*>(QStringLiteral("RibbonButton")))
            if(button->property("commandId").toString()==QLatin1String("save"))saves.append(button);
        if(saves.size()<2){printf("[LOI] duplicate save command test fixture missing\n");++fail;}
        r.setCommandState(QStringLiteral("save"),QStringLiteral("disabled"));
        for(auto* button:saves)if(button->isEnabled()){printf("[LOI] duplicate ribbon command state not synchronized\n");++fail;}
        r.resetStates({});
        for(auto* button:saves)if(!button->isEnabled()){printf("[LOI] stale disabled ribbon command after document switch\n");++fail;}
        auto* collapse=r.findChild<QToolButton*>(QStringLiteral("RibbonCollapse"));
        auto* tabs=r.findChild<QTabBar*>(QStringLiteral("RibbonTabs"));
        auto* pages=r.findChild<QStackedWidget*>();
        if(!collapse||!tabs||!pages){printf("[LOI] ribbon collapse controls missing\n");++fail;}
        else{
            const int current=tabs->currentIndex();
            r.toggleCollapsed();
            if(!collapse->isChecked()||!pages->isHidden()||tabs->isHidden()){printf("[LOI] collapse did not preserve tab row\n");++fail;}
            QMetaObject::invokeMethod(tabs,"tabBarClicked",Qt::DirectConnection,Q_ARG(int,current));
            if(collapse->isChecked()||pages->isHidden()||tabs->currentIndex()!=current){printf("[LOI] current tab click did not reopen ribbon\n");++fail;}
            r.toggleCollapsed();r.toggleCollapsed();
            if(collapse->isChecked()||pages->isHidden()){printf("[LOI] ribbon toggle round trip\n");++fail;}
        }
        if(k!=dung::DocKind::Drawing){
            auto* family=r.findChild<QComboBox*>(QStringLiteral("RibbonFontFamily"));
            auto* size=r.findChild<QComboBox*>(QStringLiteral("RibbonFontSize"));
            if(!family||!size||family->count()==0||size->count()==0){printf("[LỖI] thiếu bộ chọn font/cỡ chữ\n");++fail;}
            else{
                QString emitted;
                const auto connection=QObject::connect(&r,&Ribbon::unoCommand,&r,[&](const QString& cmd){emitted=cmd;});
                r.setCommandState(QStringLiteral(".uno:CharFontName"),family->itemText(0));
                r.setCommandState(QStringLiteral(".uno:FontHeight"),QStringLiteral("18"));
                if(family->currentIndex()!=0||size->currentText()!=QLatin1String("18")||!emitted.isEmpty()){
                    printf("[LỖI] trạng thái engine không đồng bộ hoặc phát lệnh khi cập nhật UI\n");++fail;
                }
                const QString reportedFont=family->itemText(0);
                const int familyCount=family->count(),sizeCount=size->count();
                for(int i=0;i<1000;++i) {
                    r.setCommandState(QStringLiteral(".uno:CharFontName"),reportedFont);
                    r.setCommandState(QStringLiteral(".uno:FontHeight"),QStringLiteral("18.0"));
                }
                if(!emitted.isEmpty()||family->count()!=familyCount||size->count()!=sizeCount||
                   family->currentText()!=reportedFont||size->currentText()!=QLatin1String("18")){
                    printf("[LỖI] repeated state changed ribbon or emitted commands\n");++fail;
                }
                // A user can change the local widget before the engine acknowledges.
                // The identical engine payload must still restore the true state.
                size->setCurrentIndex(-1);
                r.setCommandState(QStringLiteral(".uno:FontHeight"),QStringLiteral("18.0"));
                if(size->currentText()!=QLatin1String("18")||!emitted.isEmpty()){
                    printf("[LỖI] repeated acknowledgement did not restore widget state\n");++fail;
                }
                r.setCommandState(QStringLiteral(".uno:CharFontName"),QStringLiteral("DungOfficeTestMissingFont"));
                r.setCommandState(QStringLiteral(".uno:CharFontName"),QStringLiteral("DungOfficeTestMissingFont"));
                if(family->currentText()!=QLatin1String("DungOfficeTestMissingFont")||family->count()!=familyCount+1){
                    printf("[LỖI] missing font is not preserved exactly once\n");++fail;
                }
                // With only the platform inventory, an engine-reported
                // missing name is still display-only.
                QMetaObject::invokeMethod(family,"activated",Qt::DirectConnection,Q_ARG(int,family->currentIndex()));
                if(!emitted.isEmpty()){printf("[LỖI] fallback sent display-only missing font\n");++fail;}
                for(int i=0;i<30;++i)
                    r.setCommandState(QStringLiteral(".uno:CharFontName"),QStringLiteral("DungMissing%1").arg(i));
                if(family->count()!=familyCount+1){printf("[LỖI] missing font history accumulated\n");++fail;}
                r.setCommandState(QStringLiteral(".uno:CharFontName"),QString());
                if(family->count()!=familyCount||family->currentIndex()!=-1||!emitted.isEmpty()){
                    printf("[LỖI] empty font state retained missing font or emitted command\n");++fail;
                }
                r.setCommandState(QStringLiteral(".uno:CharFontName"),reportedFont);
                QMetaObject::invokeMethod(family,"activated",Qt::DirectConnection,Q_ARG(int,0));
                if(!emitted.startsWith(QLatin1String(".uno:CharFontName#"))){printf("[LỖI] chọn font không phát lệnh\n");++fail;}
                emitted.clear();
                QMetaObject::invokeMethod(size,"activated",Qt::DirectConnection,Q_ARG(int,size->currentIndex()));
                if(!emitted.startsWith(QLatin1String(".uno:FontHeight#"))){printf("[LỖI] chọn cỡ không phát lệnh\n");++fail;}
                // Simulate a verified engine inventory replacing the platform list.
                emitted.clear();
                r.setDocumentFonts({QStringLiteral("Engine Font A"),QStringLiteral("Engine Font B")});
                if(family->count()!=2||family->currentIndex()!=-1||!emitted.isEmpty()){
                    printf("[LỖI] inventory engine không thay thế danh sách Qt\n");++fail;
                }
                r.setCommandState(QStringLiteral(".uno:CharFontName"),QStringLiteral("Original Missing Font"));
                const int missing=family->currentIndex();
                if(missing<0||family->currentText()!=QLatin1String("Original Missing Font")){
                    printf("[LỖI] mất tên phông gốc\n");++fail;
                }
                QMetaObject::invokeMethod(family,"activated",Qt::DirectConnection,Q_ARG(int,missing));
                if(!emitted.isEmpty()){printf("[LỖI] gửi lệnh font chưa được engine xác minh\n");++fail;}
                QMetaObject::invokeMethod(family,"activated",Qt::DirectConnection,Q_ARG(int,0));
                if(!emitted.startsWith(QLatin1String(".uno:CharFontName#"))){printf("[LỖI] font engine không phát lệnh\n");++fail;}
                emitted.clear();
                r.setCommandState(QStringLiteral(".uno:CharFontName"),QStringLiteral("disabled"));
                QMetaObject::invokeMethod(family,"activated",Qt::DirectConnection,Q_ARG(int,0));
                if(!emitted.isEmpty()){printf("[LỖI] disabled font selector sent command\n");++fail;}
                r.setCommandState(QStringLiteral(".uno:CharFontName"),QStringLiteral("enabled"));
                r.setDocumentFonts({QStringLiteral("Other Document Font")});
                if(family->count()!=1||family->itemText(0)!=QLatin1String("Other Document Font")||!emitted.isEmpty()){
                    printf("[LỖI] font của tab cũ còn sót\n");++fail;
                }
                r.setDocumentFonts({});
                if(family->count()==0){printf("[LỖI] thiếu fallback khi engine không trả danh sách\n");++fail;}
                QObject::disconnect(connection);
            }
        }
        bool slideNew=false, animation=false, show=false, compactBold=false, intent=false, transitionPane=false;
        if(k==dung::DocKind::Presentation&&tabs){
            int animationClicks=0,transitionClicks=0;
            auto c1=QObject::connect(&r,&Ribbon::animationTabSelected,&r,[&]{++animationClicks;});
            auto c2=QObject::connect(&r,&Ribbon::transitionTabSelected,&r,[&]{++transitionClicks;});
            for(int i=0;i<tabs->count();++i)if(tabs->tabText(i)==QStringLiteral("Animation")||tabs->tabText(i)==QStringLiteral("Transition"))
                QMetaObject::invokeMethod(tabs,"tabBarClicked",Qt::DirectConnection,Q_ARG(int,i));
            if(animationClicks!=1||transitionClicks!=1){printf("[LOI] PPT ribbon panel routing\n");++fail;}
            QObject::disconnect(c1);QObject::disconnect(c2);
        }
        const bool office=k==dung::DocKind::Text||k==dung::DocKind::Spreadsheet;
        bool largePaste=false,numberDrop=false,styleGallery=false,fly=false,masterClose=false;
        r.resize(720,190);r.show();app.processEvents();
        for (auto* b : r.findChildren<QToolButton*>(QStringLiteral("RibbonButton"))) {
            ++built;
            if (b->icon().isNull() || b->icon().pixmap(QSize(22, 22)).isNull()) ++noIcon;
            const bool labeled=b->toolButtonStyle()==Qt::ToolButtonTextBesideIcon;
            if((b->toolButtonStyle()!=Qt::ToolButtonIconOnly && !((k==dung::DocKind::Presentation||k==dung::DocKind::Drawing)&&labeled) && !office)||
               b->toolTip().isEmpty()||b->accessibleName().isEmpty()||
               (labeled&&(b->text().isEmpty()||b->width()<b->sizeHint().width()))){
                printf("[LỖI] nút ribbon thiếu tooltip, sai kiểu hoặc thiếu chỗ cho nhãn: %s (%d/%d px)\n",qPrintable(b->property("commandId").toString()),b->width(),b->sizeHint().width());++fail;
            }
            const QString id=b->property("commandId").toString();
            if(office&&id==QLatin1String("paste")) {
                auto* drop=b->findChild<QToolButton*>(QStringLiteral("PasteOptions"));
                auto* menu=b->findChild<QMenu*>();
                largePaste=b->toolButtonStyle()==Qt::ToolButtonTextUnderIcon&&b->width()>=80&&b->height()>=80&&!b->menu()&&drop&&drop->width()<=24&&menu&&menu->actions().size()==2;
                if(largePaste){QString emitted;const auto c=QObject::connect(&r,&Ribbon::appAction,&r,[&](const QString& id){emitted=id;});
                    b->click();if(emitted!=QLatin1String("paste"))++fail;
                    menu->actions().last()->trigger();if(emitted!=QLatin1String("pasteText"))++fail;QObject::disconnect(c);}
            }
            if(id==QLatin1String(".uno:NumberFormatStandard")){
                auto* menu=b->findChild<QMenu*>(QStringLiteral("RibbonNumberFormatMenu"),Qt::FindDirectChildrenOnly);
                auto* drop=b->findChild<QToolButton*>(QStringLiteral("NumberFormatOptions"));
                numberDrop=menu&&menu->actions().size()>=4&&drop&&!b->menu()&&drop->width()<=24&&
                    b->rect().contains(drop->geometry())&&!drop->accessibleName().isEmpty();
                if(numberDrop){
                    const QString percent=QStringLiteral(".uno:NumberFormatPercent");
                    QAction* item=nullptr;QAction* standard=nullptr;
                    for(auto* action:menu->actions()){
                        if(action->property("ribbonNumberCommand").toString()==percent)item=action;
                        if(action->property("ribbonNumberCommand").toString()==QLatin1String(".uno:NumberFormatStandard"))standard=action;
                    }
                    if(!standard){printf("[LOI] explicit General format missing\n");++fail;}
                    else{
                        QString sent;const auto connection=QObject::connect(&r,&Ribbon::unoCommand,&r,[&](const QString& cmd){sent=cmd;});
                        b->click();app.processEvents();
                        if(!menu->isVisible()||!sent.isEmpty()){printf("[LOI] number format label must open menu without applying General\n");++fail;}
                        menu->hide();drop->click();app.processEvents();
                        if(!menu->isVisible()||!sent.isEmpty()){printf("[LOI] number format arrow must open menu without applying General\n");++fail;}
                        menu->hide();standard->trigger();
                        if(sent!=QLatin1String(".uno:NumberFormatStandard")){printf("[LOI] explicit General action not routed\n");++fail;}
                        QObject::disconnect(connection);
                    }
                    if(!item||!item->isCheckable()){printf("[LOI] Excel percent menu missing state binding\n");++fail;}
                    else{
                        QString emitted;
                        const auto c=QObject::connect(&r,&Ribbon::unoCommand,&r,[&](const QString& cmd){emitted=cmd;});
                        r.setCommandState(percent,QStringLiteral("true"));
                        if(!item->isChecked()||!item->isEnabled()||!emitted.isEmpty()){printf("[LOI] Excel number menu did not reflect engine state\n");++fail;}
                        item->trigger();
                        if(emitted!=percent||!item->isChecked()){printf("[LOI] Excel number menu did not wait for engine confirmation\n");++fail;}
                        emitted.clear();
                        r.setCommandState(percent,QStringLiteral("disabled"));
                        if(item->isEnabled()){printf("[LOI] Excel disabled command remained selectable in menu\n");++fail;}
                        r.resetStates({});
                        if(!item->isEnabled()||item->isChecked()||!emitted.isEmpty()){printf("[LOI] Excel menu retained stale document state\n");++fail;}
                        QObject::disconnect(c);
                    }
                }
            }
            if(id==QLatin1String("word:style1"))styleGallery=b->toolButtonStyle()==Qt::ToolButtonTextOnly&&b->width()>=112&&b->text().contains(QLatin1String("AaBbCc"));
            if(id==QLatin1String("ppt.intent"))intent=true;
            if(id==QLatin1String("ppt.transitionPane"))transitionPane=true;
            if(id==QLatin1String("ppt.animationFly"))fly=true;
            if(id==QLatin1String("ppt.masterClose"))masterClose=true;
            if(id==QLatin1String(".uno:InsertPage"))slideNew=labeled;
            if(id==QLatin1String("ppt.animationCopy"))animation=labeled;
            if(id==QLatin1String("ppt.showHere"))show=labeled;
            if(id==QLatin1String(".uno:Bold"))compactBold=!labeled;
        }
        if(k==dung::DocKind::Drawing){
            for(auto* b:r.findChildren<QToolButton*>(QStringLiteral("RibbonButton")))
                if(b->toolButtonStyle()!=Qt::ToolButtonTextBesideIcon||b->text().isEmpty()){
                    printf("[LOI] PDF ribbon command lacks readable label: %s\n",qPrintable(b->property("commandId").toString()));++fail;
                }
        }
        if(!r.findChild<QToolButton*>(QStringLiteral("RibbonAllCommands"))){
            printf("[LOI] grouped ribbon overflow is missing\n");++fail;
        }
        if(office){bool overflow=false;for(auto* sc:r.findChildren<QScrollArea*>(QStringLiteral("RibbonScroll")))if(sc->isVisible()&&sc->horizontalScrollBar()->maximum()>0)overflow=true;
            if(!overflow){printf("[LỖI] ribbon hẹp không có cuộn ngang\n");++fail;}}
        if(office&&(!largePaste||!compactBold||(k==dung::DocKind::Spreadsheet&&!numberDrop)||(k==dung::DocKind::Text&&!styleGallery))){printf("[LỖI] thiếu bố cục Ribbon Office\n");++fail;}
        if(k==dung::DocKind::Presentation&&(!slideNew||!animation||!show||!compactBold||!fly||!masterClose||!intent||!transitionPane)){
            printf("[LỖI] PowerPoint thiếu nhãn thao tác chính hoặc phông chữ không gọn\n");++fail;
        }
    }
    printf("Nút đã dựng: %d, nút không có icon: %d\n", built, noIcon);
    if (built == 0 || noIcon) { printf("[LỖI]  có nút không có icon\n"); ++fail; }
    if (!fail) printf("[ĐẠT]  mọi nút ribbon đều có icon\n");
    return fail ? 1 : 0;
}
