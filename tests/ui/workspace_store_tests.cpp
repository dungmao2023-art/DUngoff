// SPDX-License-Identifier: MPL-2.0
#include "../../app/src/extras/WorkspaceStore.h"
#include <QApplication>
#include <QCalendarWidget>
#include <QTimeEdit>
#include <QMessageBox>
#include <QEventLoop>
#include <QLabel>
#include <QComboBox>
#include <QListWidget>
#include <QTabWidget>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QTableWidget>
#include <QCheckBox>
#include <QTimer>
#include <QTemporaryDir>
#include "../../app/src/extras/DriveFolder.h"
#include <QPushButton>
#include <QPlainTextEdit>
#include <QJsonArray>
#include "../../app/src/extras/SidePanel.h"
#include <QStandardPaths>
#include <QFile>
#include <QDir>
#include <QJsonObject>
#include <QUuid>
#include <cstdio>

static bool writeRaw(const QString& path,const QByteArray& bytes) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes)==bytes.size() && f.flush();
}
static QByteArray readRaw(const QString& path) {
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly)) return {};
    return f.readAll();
}
int main(int argc,char** argv) {
    QApplication app(argc,argv);
    app.setOrganizationName(QStringLiteral("DungOfficeWorkspaceTests"));
    app.setApplicationName(QUuid::createUuid().toString(QUuid::WithoutBraces));
    QStandardPaths::setTestModeEnabled(true);
    const QString dir=workspace::dataDir();
    const QString path=dir+QStringLiteral("/workspace.json");
    const QJsonObject doc{{QStringLiteral("note"),QStringLiteral("Tiếng Việt")}};
    int result=0;
    if(!workspace::save(QStringLiteral("workspace"),doc)||workspace::load(QStringLiteral("workspace"))!=doc) result=1;
    else if(!writeRaw(path,"first broken JSON")||workspace::save(QStringLiteral("workspace"),doc)||readRaw(path)!="first broken JSON") result=2;
    else if(!workspace::load(QStringLiteral("workspace")).isEmpty()||readRaw(path+QStringLiteral(".hong"))!="first broken JSON") result=3;
    else if(!writeRaw(path,"second broken JSON")||!workspace::load(QStringLiteral("workspace")).isEmpty()||readRaw(path+QStringLiteral(".hong.1"))!="second broken JSON"||readRaw(path+QStringLiteral(".hong"))!="first broken JSON") result=4;
    else if(!workspace::save(QStringLiteral("workspace"),doc)||workspace::load(QStringLiteral("workspace"))!=doc) result=5;
    if(!result) {
        bool readable=false;
        if(workspace::load(QStringLiteral("workspace"),&readable)!=doc||!readable) result=6;
        else if(!workspace::load(QStringLiteral("missing"),&readable).isEmpty()||!readable) result=7;
        else if(!QDir(dir).mkdir(QStringLiteral("blocked.json"))) result=8;
        else if(!workspace::load(QStringLiteral("blocked"),&readable).isEmpty()||readable||
                workspace::save(QStringLiteral("blocked"),doc)) result=9;
    }
    if(!result) {
        const QJsonObject seed{{QStringLiteral("version"),1},
            {QStringLiteral("futureField"),QStringLiteral("preserve")},
            {QStringLiteral("notes"),QJsonArray{QJsonObject{{QStringLiteral("text"),QStringLiteral("Old note")}}}}};
        if(!workspace::save(QStringLiteral("workspace"),seed)) result=10;
        else {
            const auto before=readRaw(path);
            SidePanel panel;
            auto* editor=panel.findChild<QPlainTextEdit*>(QStringLiteral("WorkspaceNoteEditor"));
            auto* retry=panel.findChild<QPushButton*>(QStringLiteral("WorkspaceSaveNow"));
            auto* status=panel.findChild<QLabel*>(QStringLiteral("WorkspaceSaveStatus"));
            if(!editor||!retry||!status||editor->toPlainText()!=QStringLiteral("Old note")) result=11;
            else {
                editor->setPlainText(QStringLiteral("Ghi chú chưa lưu"));
                if(!retry->isEnabled()||!writeRaw(path,"corrupt during edit")||panel.flush()||
                    !retry->isEnabled()||editor->toPlainText()!=QStringLiteral("Ghi chú chưa lưu")||
                    readRaw(path)!="corrupt during edit") result=12;
                else if(!writeRaw(path,before)) result=13;
                else {
                    retry->click();
                    const auto saved=workspace::load(QStringLiteral("workspace"));
                    if(retry->isEnabled()||saved.value(QStringLiteral("futureField"))!=seed.value(QStringLiteral("futureField"))||
                       saved.value(QStringLiteral("notes")).toArray().at(0).toObject().value(QStringLiteral("text")).toString()!=QStringLiteral("Ghi chú chưa lưu"))
                        result=14;
                }
            }
        }
    }
    if(!result){
        const QJsonObject p1{{"id","p1"},{"name","Dự án A"},{"people",QJsonArray{QJsonObject{{"id","u1"},{"name","Nguyễn An"},{"contact",""}}}}};
        const QJsonObject p2{{"id","p2"},{"name","Dự án B"}};
        const QJsonObject task1{{"id","t1"},{"project","p1"},{"title","Việc A"},{"person","u1"},{"status",0},{"priority",1},{"due",QDate::currentDate().toString(Qt::ISODate)}};
        const QJsonObject task2{{"id","t2"},{"project","p2"},{"title","Việc B"},{"status",3}};
        auto data=workspace::load(QStringLiteral("workspace"));
        data.insert("workProjects",QJsonArray{p1,p2});data.insert("workTasks",QJsonArray{task1,task2});
        if(!workspace::save(QStringLiteral("workspace"),data))result=15;
        else {
            SidePanel panel;panel.showPage(1);
            auto* picker=panel.findChild<QComboBox*>(QStringLiteral("WorkProjectPicker"));
            auto* views=panel.findChild<QTabWidget*>(QStringLiteral("WorkViews"));
            auto* c0=panel.findChild<QListWidget*>(QStringLiteral("WorkColumn0"));
            auto* c3=panel.findChild<QListWidget*>(QStringLiteral("WorkColumn3"));
            if(!picker||!views||views->count()!=2||!c0||!c3||picker->count()!=3||c0->count()!=1||c3->count()!=0||!c0->item(0)->text().contains(QStringLiteral("Nguyễn An")))result=16;
            else {picker->setCurrentIndex(2);if(c0->count()!=0||c3->count()!=1||!c3->item(0)->text().contains(QStringLiteral("Việc B")))result=17;
                else {auto* editor=panel.findChild<QPlainTextEdit*>(QStringLiteral("WorkspaceNoteEditor"));editor->setPlainText(QStringLiteral("keep projects"));
                    if(!panel.flush()||workspace::load(QStringLiteral("workspace")).value("workTasks")!=data.value("workTasks"))result=18;}}
        }
    }
    if(!result){
        QTemporaryDir tmp;
        const auto office=drivefolder::office(tmp.path());
        if(!tmp.isValid()||office.isEmpty())result=19;
        else {
            for(const auto& cat:drivefolder::categories())if(!QFileInfo(QDir(office).filePath(cat)).isDir())result=20;
            const auto source=QDir(tmp.path()).filePath(QStringLiteral("Báo cáo.docx"));
            const auto folder=drivefolder::child(office,QStringLiteral("Word"));
            if(!writeRaw(source,"doc")||drivefolder::category(source)!=QStringLiteral("Word"))result=21;
            else {
                const auto a=drivefolder::copyFile(source,folder),b=drivefolder::copyFile(source,folder);
                if(a.isEmpty()||b.isEmpty()||a==b||readRaw(a)!="doc"||readRaw(b)!="doc"||!drivefolder::inFolder(a,folder)||drivefolder::inFolder(source,folder))result=22;
                QString error;if(!drivefolder::copyFile(source,QString(),&error).isEmpty()||error.isEmpty()||drivefolder::fileError(QFileDevice::ResourceError,{}).isEmpty())result=32;
            }
        }
        if(!result){
            SidePanel panel;panel.showPage(1);
            const auto snapshot=panel.exportWorkProject();
            if(snapshot.isEmpty()||!panel.importWorkProject(snapshot))result=23;
            else {
                const auto imported=panel.exportWorkProject();
                const auto old=snapshot.value("project").toObject(),next=imported.value("project").toObject();
                if(old.value("id")==next.value("id")||imported.value("tasks").toArray().size()!=1||
                   imported.value("tasks").toArray().at(0).toObject().value("person")!=next.value("people").toArray().at(0).toObject().value("id"))result=24;
                auto broken=snapshot;broken.insert("version",99);if(panel.importWorkProject(broken))result=25;
            }
        }
    }
    if(!result){
        SidePanel panel;panel.showPage(1);
        auto* add=panel.findChild<QPushButton*>(QStringLiteral("WorkAddProject"));
        auto* addTask=panel.findChild<QPushButton*>(QStringLiteral("WorkAddTask0"));
        auto* picker=panel.findChild<QComboBox*>(QStringLiteral("WorkProjectPicker"));
        auto* calendar=panel.findChild<QListWidget*>(QStringLiteral("WorkCalendarEvents"));
        if(!add||!addTask||!picker||!calendar)result=26;
        else{
            QTimer::singleShot(0,&panel,[&]{
                auto* d=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if(!d){result=27;return;}
                auto* name=d->findChild<QLineEdit*>(QStringLiteral("WorkProjectName"));
                auto* people=d->findChild<QTableWidget*>(QStringLiteral("WorkProjectPeople"));
                auto* buttons=d->findChild<QDialogButtonBox*>();
                if(!name||!people||!buttons){result=27;d->reject();return;}
                name->setText(QStringLiteral("Dự án mới"));
                people->insertRow(0);auto* n=new QTableWidgetItem(QStringLiteral("Hà"));
                n->setData(Qt::UserRole,QStringLiteral("person-test"));
                people->setItem(0,0,n);people->setItem(0,1,new QTableWidgetItem(QStringLiteral("")));
                buttons->button(QDialogButtonBox::Save)->click();
            });
            add->click();
            if(!result&&picker->currentText()!=QStringLiteral("Dự án mới"))result=28;
            if(!result){
                QTimer::singleShot(0,&panel,[&]{
                    auto* d=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                    if(!d){result=29;return;}
                    auto* title=d->findChild<QLineEdit*>(QStringLiteral("WorkTaskTitle"));
                    auto* who=d->findChild<QComboBox*>(QStringLiteral("WorkTaskPerson"));
                    auto* due=d->findChild<QCheckBox*>(QStringLiteral("WorkTaskHasDue"));
                    auto* status=d->findChild<QComboBox*>(QStringLiteral("WorkTaskStatus"));
                    auto* buttons=d->findChild<QDialogButtonBox*>();
                    if(!title||!who||!due||!status||!buttons||who->count()!=2||who->itemText(1)!=QStringLiteral("Hà")){result=29;d->reject();return;}
                    auto* group=d->findChild<QComboBox*>(QStringLiteral("WorkTaskGroup"));if(!group){result=33;d->reject();return;}group->setEditText(QStringLiteral("Vận hành nội bộ"));
                    title->setText(QStringLiteral("Kiểm tra Kanban"));who->setCurrentIndex(1);due->setChecked(true);status->setCurrentIndex(2);
                    buttons->button(QDialogButtonBox::Save)->click();
                });
                addTask->click();
                auto* c2=panel.findChild<QListWidget*>(QStringLiteral("WorkColumn2"));
                if(!result&&(!c2||c2->count()!=1||!calendar->count()||!panel.flush()))result=30;
                if(!result){const auto snap=panel.exportWorkProject();const auto tasks=snap.value("tasks").toArray();
                    if(tasks.size()!=1||tasks.at(0).toObject().value("person").toString()!=QStringLiteral("person-test")||tasks.at(0).toObject().value("status").toInt()!=2||tasks.at(0).toObject().value("group").toString()!=QStringLiteral("Vận hành nội bộ"))result=31;}
            }
        }
    }
    if(!result){
        auto data=workspace::load(QStringLiteral("workspace"));
        data.insert("notes",QJsonArray{QJsonObject{{"id","a"},{"text","First note"}},QJsonObject{{"id","b"},{"text","Ghi chú tìm kiếm"}}});
        if(!workspace::save(QStringLiteral("workspace"),data))result=34;
        else {
            SidePanel panel;
            auto* search=panel.findChild<QLineEdit*>(QStringLiteral("WorkspaceNoteSearch"));
            auto* list=panel.findChild<QListWidget*>(QStringLiteral("WorkspaceNoteList"));
            auto* editor=panel.findChild<QPlainTextEdit*>(QStringLiteral("WorkspaceNoteEditor"));
            if(!search||!list||!editor)result=35;
            else {
                search->setText(QStringLiteral("tìm kiếm"));
                if(!list->item(0)->isHidden()||list->item(1)->isHidden()||editor->toPlainText()!=QStringLiteral("Ghi chú tìm kiếm"))result=36;
                else {
                    editor->setPlainText(QStringLiteral("Ghi chú tìm kiếm đã sửa"));
                    if(!panel.flush())result=37;
                    const auto saved=workspace::load(QStringLiteral("workspace")).value("notes").toArray();
                    if(saved.at(0).toObject().value("text").toString()!=QStringLiteral("First note")||saved.at(1).toObject().value("text").toString()!=QStringLiteral("Ghi chú tìm kiếm đã sửa"))result=38;
                    search->setText(QStringLiteral("không tồn tại"));
                    if(editor->isEnabled())result=39;
                    search->clear();
                    if(!editor->isEnabled())result=40;
                }
            }
        }
    }
    if(!result){
        // Test real add/filter/edit controls and reconstruct the workspace from disk.
        const QDate day=QDate::currentDate().addDays(2);
        auto data=workspace::load(QStringLiteral("workspace"));
        data.insert("contacts",QJsonArray{QJsonObject{{"name","Existing"},{"phone","00123"},{"email",""},{"status",""}}});
        data.insert("events",QJsonArray{});data.insert("dayNotes",QJsonObject{});
        if(!workspace::save(QStringLiteral("workspace"),data))result=41;
        else {
            {
                SidePanel panel;panel.showPage(2);
                auto* table=panel.findChild<QTableWidget*>(QStringLiteral("WorkspaceContactTable"));
                auto* filter=panel.findChild<QComboBox*>(QStringLiteral("WorkspaceContactFilter"));
                auto* search=panel.findChild<QLineEdit*>(QStringLiteral("WorkspaceContactSearch"));
                auto* add=panel.findChild<QPushButton*>(QStringLiteral("WorkspaceContactAdd"));
                if(!table||!filter||!search||!add||table->rowCount()!=1)result=42;
                else{
                    add->click();
                    if(table->rowCount()!=2)result=43;
                    else{
                        table->item(1,0)->setText(QStringLiteral("Liên hệ thử"));
                        table->item(1,1)->setText(QStringLiteral("0900000000"));
                        table->item(1,2)->setText(QStringLiteral("fixture@example.invalid"));
                        search->setText(QStringLiteral("Liên hệ thử"));
                        if(table->rowCount()!=1||table->item(0,1)->text()!=QStringLiteral("0900000000"))result=44;
                        else{
                            auto* status=qobject_cast<QComboBox*>(table->cellWidget(0,3));
                            if(!status||status->count()<2)result=45;
                            else{
                                filter->setCurrentIndex(status->currentIndex()+1);
                                status=qobject_cast<QComboBox*>(table->cellWidget(0,3));
                                if(!status)result=46;
                                else{
                                    const int target=(status->currentIndex()+1)%status->count();
                                    status->setCurrentIndex(target);
                                    QEventLoop loop;QTimer::singleShot(20,&loop,&QEventLoop::quit);loop.exec();
                                    if(table->rowCount()!=0)result=47;
                                    filter->setCurrentIndex(target+1);
                                    if(table->rowCount()!=1)result=48;
                                }
                            }
                        }
                    }
                }
                panel.showPage(1);
                auto* cal=panel.findChild<QCalendarWidget*>(QStringLiteral("WorkspaceCalendar"));
                auto* note=panel.findChild<QPlainTextEdit*>(QStringLiteral("WorkspaceDayNote"));
                auto* title=panel.findChild<QLineEdit*>(QStringLiteral("WorkspaceEventTitle"));
                auto* addEvent=panel.findChild<QPushButton*>(QStringLiteral("WorkspaceEventAdd"));
                auto* events=panel.findChild<QListWidget*>(QStringLiteral("WorkCalendarEvents"));
                if(!result&&(!cal||!note||!title||!addEvent||!events))result=49;
                if(!result){
                    cal->setSelectedDate(day);note->setPlainText(QStringLiteral("Ghi chú ngày thử"));
                    title->setText(QStringLiteral("Lịch thử"));addEvent->click();
                    if(!events->count()||!events->item(0)->text().contains(QStringLiteral("Lịch thử")))result=50;
                    else {
                        events->itemDoubleClicked(events->item(0));
                        if(!events->item(0)->font().strikeOut())result=51;
                    }
                    cal->setSelectedDate(day.addDays(1));
                    if(!note->toPlainText().isEmpty())result=52;
                    cal->setSelectedDate(day);
                    if(note->toPlainText()!=QStringLiteral("Ghi chú ngày thử")||!panel.flush())result=53;
                }
            }
            if(!result){
                SidePanel reopened;
                reopened.showPage(2);
                auto* table=reopened.findChild<QTableWidget*>(QStringLiteral("WorkspaceContactTable"));
                auto* search=reopened.findChild<QLineEdit*>(QStringLiteral("WorkspaceContactSearch"));
                auto* remove=reopened.findChild<QPushButton*>(QStringLiteral("WorkspaceContactDelete"));
                if(!table||!search||!remove||table->rowCount()!=2)result=54;
                else{
                    search->setText(QStringLiteral("Liên hệ thử"));
                    if(table->rowCount()!=1||table->item(0,1)->text()!=QStringLiteral("0900000000"))result=55;
                    else {
                        table->selectRow(0);
                        QTimer::singleShot(0,&reopened,[]{
                            if(auto* msg=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                                if(auto* yes=msg->button(QMessageBox::Yes))yes->click();
                        });
                        remove->click();search->clear();
                        if(table->rowCount()!=1||table->item(0,1)->text()!=QStringLiteral("00123"))result=56;
                    }
                }
                reopened.showPage(1);
                auto* cal=reopened.findChild<QCalendarWidget*>(QStringLiteral("WorkspaceCalendar"));
                auto* note=reopened.findChild<QPlainTextEdit*>(QStringLiteral("WorkspaceDayNote"));
                auto* events=reopened.findChild<QListWidget*>(QStringLiteral("WorkCalendarEvents"));
                auto* removeEvent=reopened.findChild<QPushButton*>(QStringLiteral("WorkspaceEventDelete"));
                if(!result&&(!cal||!note||!events||!removeEvent))result=57;
                if(!result){
                    cal->setSelectedDate(day);
                    if(note->toPlainText()!=QStringLiteral("Ghi chú ngày thử")||!events->count()||!events->item(0)->font().strikeOut())result=58;
                    else {
                        events->setCurrentRow(0);removeEvent->click();
                        if(!reopened.flush()||!workspace::load(QStringLiteral("workspace")).value("events").toArray().isEmpty())result=59;
                    }
                }
            }
        }
    }
    if(!result){
        // Explicit reminders are checked even when the calendar is not visible.
        // Yesterday avoids reliance on the current minute boundary.
        auto seed=workspace::load(QStringLiteral("workspace"));
        const auto yesterday=QDate::currentDate().addDays(-1).toString(Qt::ISODate);
        const auto tomorrow=QDate::currentDate().addDays(1).toString(Qt::ISODate);
        seed.insert("events",QJsonArray{
            QJsonObject{{"date",yesterday},{"title","due"},{"remindTime","00:00"},{"done",false}},
            QJsonObject{{"date",yesterday},{"title","done"},{"remindTime","00:00"},{"done",true}},
            QJsonObject{{"date",yesterday},{"title","no time"},{"done",false}},
            QJsonObject{{"date",tomorrow},{"title","future"},{"remindTime","23:59"},{"done",false}}});
        if(!workspace::save(QStringLiteral("workspace"),seed))result=60;
        else{
            {
                SidePanel panel;QStringList seen;
                QObject::connect(&panel,&SidePanel::remindersDue,&panel,[&](const QStringList& titles){seen+=titles;});
                QMetaObject::invokeMethod(&panel,"checkReminders",Qt::DirectConnection);
                QMetaObject::invokeMethod(&panel,"checkReminders",Qt::DirectConnection);
                if(seen!=QStringList{QStringLiteral("due")}||!panel.flush())result=61;
                auto* enabled=panel.findChild<QCheckBox*>("WorkspaceReminderEnabled");
                auto* time=panel.findChild<QTimeEdit*>("WorkspaceReminderTime");
                auto* cal=panel.findChild<QCalendarWidget*>("WorkspaceCalendar");
                auto* title=panel.findChild<QLineEdit*>("WorkspaceEventTitle");
                auto* add=panel.findChild<QPushButton*>("WorkspaceEventAdd");
                if(!result&&(!enabled||!time||!cal||!title||!add||time->isEnabled()))result=62;
                if(!result){
                    cal->setSelectedDate(QDate::currentDate().addDays(1));
                    enabled->setChecked(true);time->setTime(QTime(8,30));title->setText("morning");add->click();
                    if(!panel.flush()||workspace::load("workspace").value("events").toArray().last().toObject().value("remindTime").toString()!="08:30")result=63;
                }
            }
            if(!result){
                SidePanel reopened;int calls=0;
                QObject::connect(&reopened,&SidePanel::remindersDue,&reopened,[&](const QStringList&){++calls;});
                QMetaObject::invokeMethod(&reopened,"checkReminders",Qt::DirectConnection);
                if(calls!=0)result=64;
            }
        }
    }
    QDir(dir).removeRecursively();
    if(result) std::fprintf(stderr,"WORKSPACE_STORE_FAIL %d\n",result);
    else std::puts("WORKSPACE_STORE_PASS Unicode, corrupt overwrite guard, two preserved backups, recovery save, unreadable target rejected, note retry preserves pending edits; calendar and contact CRUD/filter/reopen; reminder due/done/future/no-time and persisted one-shot delivery");
    return result;
}
