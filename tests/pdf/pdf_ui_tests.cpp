#include <algorithm>
#include <QAbstractItemModel>
#include <QTextCursor>
// SPDX-License-Identifier: MPL-2.0
#include "pdf/PdfToolsDialog.h"
#include "pdf/PdfOps.h"
#include "pdf/PdfTextEdit.h"
#include "print/PrintRender.h"
#include <QApplication>
#include <QFile>
#include <QVBoxLayout>
#include <QElapsedTimer>
#include <QThread>
#include <QColor>
#include <QTemporaryDir>
#include <QTimer>
#include <QPushButton>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QListWidget>
#include <QSpinBox>
#include <QComboBox>
#include <QInputDialog>
#include <QMessageBox>
#include <QProgressDialog>
#include <QFileDialog>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QFileInfo>
#include <QDir>
#include <iostream>

int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);
    QTemporaryDir temp;
    if(!temp.isValid())return 1;
    const auto source=temp.filePath(QStringLiteral("reader-test.pdf"));
    {
        // Standard PDF font rather than a Qt subset font: native replacement
        // tests must exercise predictable glyph coverage on every platform.
        QByteArray bytes="%PDF-1.4\n";
        QList<qint64> offsets;
        auto obj=[&](const QByteArray& body){
            offsets.append(bytes.size());
            bytes+=QByteArray::number(offsets.size())+" 0 obj\n"+body+"\nendobj\n";
        };
        obj("<< /Type /Catalog /Pages 2 0 R >>");
        obj("<< /Type /Pages /Count 2 /Kids [4 0 R 6 0 R] >>");
        obj("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>");
        for(int i=0;i<2;++i){
            obj("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /F1 3 0 R >> >> /Contents "+
                QByteArray::number(5+i*2)+" 0 R >>");
            const QByteArray stream=i==0?"BT /F1 24 Tf 72 720 Td (PAGE ONE) Tj ET":"BT /F1 24 Tf 72 720 Td (PAGE TWO) Tj ET";
            obj("<< /Length "+QByteArray::number(stream.size())+" >>\nstream\n"+stream+"\nendstream");
        }
        const auto xref=bytes.size();
        bytes+="xref\n0 "+QByteArray::number(offsets.size()+1)+"\n0000000000 65535 f \n";
        for(auto offset:offsets)bytes+=QByteArray::number(offset).rightJustified(10,'0')+" 00000 n \n";
        bytes+="trailer\n<< /Size "+QByteArray::number(offsets.size()+1)+" /Root 1 0 R >>\nstartxref\n"+QByteArray::number(xref)+"\n%%EOF\n";
        QFile output(source);
        if(!output.open(QIODevice::WriteOnly)||output.write(bytes)!=bytes.size())return 1;
    }
    const auto hash=dungpdf::fingerprint(source);
    int failures=0;bool ran=false;
    auto check=[&](bool ok,const char* label){
        std::cout<<(ok?"PASS ":"FAIL ")<<label<<std::endl;
        if(!ok)++failures;
    };
    const auto preview=printrender::previewText(source,2,QSize(480,640),QStringLiteral("PAGE TWO"));
    check(preview.error.isEmpty()&&!preview.image.isNull()&&preview.text.contains("PAGE TWO")&&
          !preview.matches.isEmpty(),"Single native PDF page preview returns raster, text and match geometry");
    const auto plain=printrender::previewText(source,1,QSize(480,640),QString());
    check(plain.error.isEmpty()&&!plain.image.isNull()&&plain.text.contains("PAGE ONE")&&plain.matches.isEmpty(),
          "Ordinary page reading returns text without a search query");
    {
        const qsizetype budget=qsizetype(plain.image.sizeInBytes()+plain.text.size()*2+1024);
        printrender::PagePreviewCache cache(budget);
        printrender::PagePreview result;
        cache.put(1,plain);
        check(cache.get(1,&result)&&result.image==plain.image&&result.text==plain.text,
              "Reader cache preserves page raster and extracted text");
        result.text="local mutation";
        check(cache.get(1,&result)&&result.text==plain.text,"Cached preview is isolated from caller changes");
        cache.put(2,preview);
        check(!cache.get(2,&result)&&cache.get(1,&result),"Search overlays are not reused as plain page previews");
        cache.put(3,plain);
        check(!cache.get(1,&result)&&cache.get(3,&result),"Page cache evicts old raster under byte budget");
        cache.clear();
        check(!cache.get(3,&result),"Page cache invalidation removes prior revision");
    }
    // Never silently downgrade the reader test when the verified SDK is configured.
#ifdef DUNG_HAVE_PDFIUM_EDIT
    check(pdfedit::available(),"reader test has real PDFium editing backend");
#else
    check(!pdfedit::available(),"optional PDFium backend unavailable as configured");
#endif
    {
        QWidget host;
        auto* reader=PdfToolsDialog::createEmbeddedReader(&host,source);
        check(reader&&reader->parentWidget()==&host&&!reader->isWindow(),"PDF reader embedded in document host");
        if(reader){
            auto* layout=new QVBoxLayout(&host);
            layout->addWidget(reader);host.resize(1100,820);host.show();QApplication::processEvents();
            auto* sidebar=reader->findChild<QWidget*>("PdfContextSidebar");
            auto* sidebarToggle=reader->findChild<QPushButton*>("PdfContextToggle");
            check(sidebar&&sidebarToggle&&sidebarToggle->isChecked()&&sidebar->isVisible(),
                  "Embedded PDF contextual sidebar visible by default");
            if(sidebar&&sidebarToggle){
                sidebarToggle->click();QApplication::processEvents();
                check(sidebar->isHidden(),"PDF contextual sidebar collapses");
                sidebarToggle->click();QApplication::processEvents();
                check(sidebar->isVisible(),"PDF contextual sidebar reopens");
                auto* direct=reader->findChild<QPushButton*>("pdfDirectEditMode");
                auto* color=reader->findChild<QPushButton*>("pdfTextColor");
                check(direct&&sidebar->isAncestorOf(direct)&&color&&color->isHidden(),
                      "PDF sidebar reuses native actions and hides text styling without an active edit");
            }
            auto* file=reader->findChild<QLineEdit*>("pdfReaderSource");
            auto* next=reader->findChild<QPushButton*>("pdfNextPage");
            auto* page=reader->findChild<QSpinBox*>("pdfPageNumber");
            check(file&&file->text()!=source&&dungpdf::fingerprint(file->text())==hash&&!reader->readerDirty(),"embedded reader starts private edit session");
            if(pdfedit::available()){
                auto* mode=reader->findChild<QPushButton*>("pdfDirectEditMode");
                check(mode&&mode->isEnabled()&&mode->isChecked(),"embedded PDF opens with native text editing active");
                if(mode){mode->setChecked(false);reader->editReader();
                    check(mode->isChecked(),"shell edit action activates native PDF text mode");}
            }
            if(pdfedit::available()&&file){
                auto* canvas=reader->findChild<QWidget*>("pdfPageCanvas");
                auto* props=reader->findChild<QWidget*>("PdfContextTextProperties");
                auto* scale=reader->findChild<QComboBox*>("PdfContextScalePreset");
                const auto base=file->text();
                const auto objects=pdfedit::inspectTextObjects(base,1,hash);
                const auto image=printrender::previewText(base,1,QSize(1800,2520),QString()).image;
                check(canvas&&props&&scale&&props->isHidden(),"Inline PDF properties hidden until native text is selected");
                if(canvas&&props&&scale&&objects.objects.size()==1&&!image.isNull()){
                    const auto size=QSizeF(image.size()).scaled(QSizeF(canvas->size()),Qt::KeepAspectRatio);
                    const auto point=objects.objects.first().bounds.center();
                    const QPointF hit((canvas->width()-size.width())/2+point.x()*size.width(),
                        (canvas->height()-size.height())/2+point.y()*size.height());
                    QMouseEvent click(QEvent::MouseButtonPress,hit,canvas->mapToGlobal(hit.toPoint()),
                        Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                    QApplication::sendEvent(canvas,&click);QApplication::processEvents();
                    auto* field=canvas->findChild<QLineEdit*>("pdfInlineTextEditor");
                    check(field&&!field->isHidden()&&props->isVisible(),"Native text selection exposes inline sidebar properties");
                    if(field&&!field->isHidden()){
                        const int preset=scale->findData(125);
                        check(preset>=0,"125 percent size preset available");
                        if(preset>=0){
                            scale->setCurrentIndex(preset);
                            QMetaObject::invokeMethod(scale,"activated",Qt::DirectConnection,Q_ARG(int,preset));
                            QApplication::processEvents();
                            check(reader->readerDirty()&&dungpdf::fingerprint(base)==hash,
                                "Sidebar size change remains an unapplied draft without file mutation");
                        }
                        QKeyEvent esc(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                        QApplication::sendEvent(field,&esc);QApplication::processEvents();
                        check(!reader->readerDirty()&&props->isHidden()&&dungpdf::fingerprint(base)==hash,
                            "Esc discards styling draft and hides sidebar properties");
                    }
                }else check(false,"Embedded native text properties fixture available");
            }
            if(next&&page){next->click();check(page->value()==2,"embedded reader page navigation");}
            auto* zoom=reader->findChild<QComboBox*>("pdfReaderZoom");
            check(zoom!=nullptr,"embedded zoom control present");
            if(zoom){reader->zoomReader(0);const int base=zoom->currentIndex();reader->zoomReader(1);check(zoom->currentIndex()==base+1,"native zoom in one step");reader->zoomReader(-1);check(zoom->currentIndex()==base,"native zoom out one step");}
            check(reader->confirmReaderClose()&&dungpdf::fingerprint(source)==hash,"embedded reader clean close protects original");
            delete reader;
        }
    }
    // Drive a real image through the embedded production canvas. The
    // asynchronous preview must never publish a PDF or enter undo history
    // until the mouse is released.
    if(pdfedit::available()){
        const auto png=temp.filePath("drag-source.png");
        QImage green(80,40,QImage::Format_RGB32);green.fill(QColor(15,160,40));
        const auto imagePdf=temp.filePath("drag-source.pdf");
        check(green.save(png)&&pdfedit::insertImage(source,1,png,QPointF(.35,.45),20,hash,imagePdf).ok,
              "Create real PDF image drag fixture");
        const auto imageHash=dungpdf::fingerprint(imagePdf);
        if(imageHash.size()==32){
            QWidget host;auto* layout=new QVBoxLayout(&host);
            auto* reader=PdfToolsDialog::createEmbeddedReader(&host,imagePdf);
            check(reader!=nullptr,"Open native image gesture fixture");
            if(reader){
                layout->addWidget(reader);host.resize(1100,820);host.show();QApplication::processEvents();
                auto* canvas=reader->findChild<QWidget*>("pdfPageCanvas");
                auto* toggle=reader->findChild<QPushButton*>("pdfImageToolsToggle");
                auto* move=reader->findChild<QPushButton*>("pdfMoveImage");
                auto* file=reader->findChild<QLineEdit*>("pdfReaderSource");
                auto* undo=reader->findChild<QPushButton*>("pdfSessionUndo");
                check(canvas&&toggle&&move&&file&&undo,"Native image gesture controls exist");
                if(canvas&&toggle&&move&&file&&undo){
                    const auto working=file->text();
                    const auto raster=printrender::previewText(working,1,QSize(1800,2520),QString()).image;
                    auto pixel=[&](QPointF normalized){
                        const auto size=QSizeF(raster.size()).scaled(QSizeF(canvas->size()),Qt::KeepAspectRatio);
                        return QPointF((canvas->width()-size.width())/2+normalized.x()*size.width(),
                                       (canvas->height()-size.height())/2+normalized.y()*size.height());
                    };
                    auto mouse=[&](QEvent::Type type,QPointF normalized,Qt::MouseButton button,Qt::MouseButtons buttons){
                        const auto at=pixel(normalized);
                        QMouseEvent event(type,at,canvas->mapToGlobal(at.toPoint()),button,buttons,Qt::NoModifier);
                        QApplication::sendEvent(canvas,&event);
                    };
                    auto* direct=reader->findChild<QPushButton*>("pdfDirectEditMode");
                    check(direct&&direct->isChecked(),"Direct edit mode ready for image recognition");
                    mouse(QEvent::MouseButtonPress,QPointF(.35,.45),Qt::LeftButton,Qt::LeftButton);
                    mouse(QEvent::MouseButtonRelease,QPointF(.35,.45),Qt::LeftButton,Qt::NoButton);
                    QApplication::processEvents();
                    check(toggle->isChecked()&&move->isChecked()&&!reader->readerDirty()&&
                          dungpdf::fingerprint(working)==imageHash,
                          "Direct click selects native PDF image without changing PDF");
                    // Keep the established drag regression independent of the automatic mode check.
                    toggle->setChecked(false);toggle->setChecked(true);move->setChecked(true);
                    QApplication::processEvents();
                    mouse(QEvent::MouseButtonPress,QPointF(.35,.45),Qt::LeftButton,Qt::LeftButton);
                    mouse(QEvent::MouseMove,QPointF(.58,.63),Qt::NoButton,Qt::LeftButton);
                    QElapsedTimer timer;timer.start();
                    while(!canvas->property("pdfLivePreviewFrames").toInt()&&timer.elapsed()<5000){
                        QApplication::processEvents();QThread::msleep(10);
                    }
                    check(canvas->property("pdfLivePreviewFrames").toInt()>0&&!reader->readerDirty()&&
                          dungpdf::fingerprint(working)==imageHash,
                          "Actual PDF drag preview rendered before release without editing file");
                    QKeyEvent cancel(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                    QApplication::sendEvent(canvas,&cancel);
                    check(!reader->readerDirty()&&!move->isChecked()&&dungpdf::fingerprint(working)==imageHash,
                          "Escape cancels native live image gesture");
                    move->click();QApplication::processEvents();
                    mouse(QEvent::MouseButtonPress,QPointF(.35,.45),Qt::LeftButton,Qt::LeftButton);
                    mouse(QEvent::MouseMove,QPointF(.58,.63),Qt::NoButton,Qt::LeftButton);
                    mouse(QEvent::MouseButtonRelease,QPointF(.58,.63),Qt::LeftButton,Qt::NoButton);
                    check(reader->readerDirty()&&undo->isEnabled()&&dungpdf::fingerprint(working)==imageHash,
                          "Mouse release commits image gesture only to RAM journal");
                    if(undo->isEnabled())undo->click();
                    check(!reader->readerDirty()&&dungpdf::fingerprint(imagePdf)==imageHash,
                          "Undo image gesture restores clean PDF reader");
                }
                delete reader;
            }
        }
    }
    QTimer::singleShot(0,&app,[&]{
        auto* dlg=qobject_cast<PdfToolsDialog*>(QApplication::activeModalWidget());
        if(!dlg){check(false,"reader dialog open");QApplication::exit(1);return;}
        ran=true;
        auto* tools=dlg->findChild<QListWidget*>("pdfToolList");
        auto* file=dlg->findChild<QLineEdit*>("pdfReaderSource");
        auto* row=dlg->findChild<QWidget*>("pdfReaderSourceRow");
        auto* search=dlg->findChild<QWidget*>("pdfSearchPanel");
        auto* query=dlg->findChild<QLineEdit*>("pdfSearchQuery");
        auto* searchToggle=dlg->findChild<QPushButton*>("pdfSearchToggle");
        auto* textToggle=dlg->findChild<QPushButton*>("pdfTextToggle");
        auto* extracted=dlg->findChild<QPlainTextEdit*>("pdfExtractedText");
        auto* pageList=dlg->findChild<QListWidget*>("pdfReaderPageList");
        auto* pageListToggle=dlg->findChild<QPushButton*>("pdfPageListToggle");
        auto* next=dlg->findChild<QPushButton*>("pdfNextPage");
        auto* page=dlg->findChild<QSpinBox*>("pdfPageNumber");
        auto* start=dlg->findChild<QPushButton*>("pdfSessionStart");
        auto* cancel=dlg->findChild<QPushButton*>("pdfSessionCancel");
        if(!tools||!file||!row||!search||!query||!searchToggle||!textToggle||!extracted||!next||!page||!start||!cancel||!pageList||!pageListToggle){
            check(false,"reader controls present");dlg->reject();return;
        }
        check(file->text()==source&&page->value()==1&&page->maximum()==2&&next->isEnabled(),"automatically open first page");
        check(search->isHidden()&&extracted->isHidden()&&pageList->isHidden(),"compact reading layout by default");
        auto* imagePanel=dlg->findChild<QWidget*>("pdfImageToolsPanel");
        auto* imageToggle=dlg->findChild<QPushButton*>("pdfImageToolsToggle");
        auto* deleteImage=dlg->findChild<QPushButton*>("pdfDeleteImage");
        check(imagePanel&&imageToggle&&deleteImage&&imagePanel->isHidden(),"image tools hidden by default");
        if(imagePanel&&imageToggle&&deleteImage){
            imageToggle->click();check(!imagePanel->isHidden(),"image tools open on demand");
            auto* noteControl=dlg->findChild<QPushButton*>("pdfAddNote");
            check(noteControl!=nullptr,"image test can verify page and qpdf readiness");
            const bool ready=noteControl&&noteControl->isEnabled()&&pdfedit::available();
            check(deleteImage->isEnabled()==ready,"image mode reflects loaded page and actual PDFium/qpdf capabilities");
#ifdef DUNG_HAVE_PDFIUM_EDIT
            check(ready,"real SDK build must enable image editing on loaded page with qpdf");
#endif
            if(ready){deleteImage->click();check(deleteImage->isChecked(),"image placement mode activated");}
            else {check(!deleteImage->isChecked()&&!imageToggle->toolTip().isEmpty(),"unavailable image mode remains disabled with explanation");}
            imageToggle->click();check(imagePanel->isHidden()&&!deleteImage->isChecked(),"closing image tools cancels hidden edit mode");
        }
        pageListToggle->click();
        check(!pageList->isHidden()&&pageList->count()==2,"show page list on demand");
        pageListToggle->click();
        check(pageList->isHidden(),"hide page list without losing document");
        next->click();
        check(page->value()==2&&extracted->toPlainText().contains("PAGE TWO"),"navigate to real second page");
        auto* jump=dlg->findChild<QPushButton*>("pdfReaderJump");
        check(jump!=nullptr,"direct page jump control present");
        if(jump){
            int resets=0,removals=0,insertions=0;
            auto* model=pageList->model();
            const auto reset=QObject::connect(model,&QAbstractItemModel::modelReset,dlg,[&]{++resets;});
            const auto removed=QObject::connect(model,&QAbstractItemModel::rowsRemoved,dlg,[&]{++removals;});
            const auto inserted=QObject::connect(model,&QAbstractItemModel::rowsInserted,dlg,[&]{++insertions;});
            auto cursor=extracted->textCursor();cursor.select(QTextCursor::Document);extracted->setTextCursor(cursor);
            jump->click();
            check(extracted->textCursor().hasSelection()&&page->value()==2,"same-page jump preserves reader text selection");
            page->setValue(1);jump->click();
            check(extracted->toPlainText().contains("PAGE ONE"),"jump back to first page");
            page->setValue(2);jump->click();
            check(extracted->toPlainText().contains("PAGE TWO")&&resets==0&&removals==0&&insertions==0,
                  "direct in-window jumps reuse page list without resets");
            QObject::disconnect(reset);QObject::disconnect(removed);QObject::disconnect(inserted);
        }
        auto* ocrPage=dlg->findChild<QPushButton*>("pdfReaderOcrPage");
        auto* ocrFirst=dlg->findChild<QSpinBox*>("pdfOcrFirst");
        auto* ocrLast=dlg->findChild<QSpinBox*>("pdfOcrLast");
        auto* ocrSource=dlg->findChild<QLineEdit*>("pdfOcrSource");
        auto* ocrBack=dlg->findChild<QPushButton*>("pdfOcrBack");
        if(!ocrPage||!ocrFirst||!ocrLast||!ocrSource||!ocrBack){check(false,"OCR bridge controls present");dlg->reject();return;}
        ocrPage->click();
        check(ocrBack->isVisible()&&ocrSource->text()==source&&ocrFirst->value()==2&&ocrLast->value()==2,"OCR opens current page only");
        ocrBack->click();
        check(ocrPage->isVisible()&&page->value()==2,"return from OCR preserves reader page");
        searchToggle->click();query->setText("PAGE");
        check(!search->isHidden()&&page->value()==2&&extracted->toPlainText().contains("PAGE TWO"),"typing search does not clear reading page");
        auto* submit=dlg->findChild<QPushButton*>("pdfSearchSubmit");int searchCalls=0;
        check(submit!=nullptr,"search submit control present");
        if(submit)QObject::connect(submit,&QPushButton::clicked,dlg,[&searchCalls]{++searchCalls;});
        query->setText("NO SUCH TEXT 1937");
        QMetaObject::invokeMethod(query,"returnPressed",Qt::DirectConnection);
        check(searchCalls==1,"Enter submits exactly once");
        check(page->value()==2&&extracted->toPlainText().contains("PAGE TWO"),"search miss keeps reading page");
        query->setText("PAGE");
        QMetaObject::invokeMethod(query,"returnPressed",Qt::DirectConnection);
        check(!pageList->isHidden()&&pageList->count()==2,"search hits reveal results list");
        query->setText("PAGE TWO");
        check(extracted->toPlainText().contains("PAGE ONE"),"changing query keeps current reading page");
        pageListToggle->click();
        searchToggle->click();textToggle->click();
        check(search->isHidden()&&!extracted->isHidden(),"toggle extracted text panel");
        textToggle->click();
        start->click();
        const auto working=file->text();
        check(working!=source&&dungpdf::fingerprint(working)==hash&&!row->isEnabled()&&!tools->isEnabled()&&!cancel->isHidden()&&!ocrPage->isEnabled(),
              "session snapshot and lock other tools");
        cancel->click();
        check(file->text()==source&&row->isEnabled()&&tools->isEnabled()&&cancel->isHidden()&&dungpdf::fingerprint(source)==hash,
              "cancel returns to original without changing it");
        // Drive a real note through the canvas, not a private test-only API.
        auto* canvas=dlg->findChild<QWidget*>("pdfPageCanvas");
        auto* note=dlg->findChild<QPushButton*>("pdfAddNote");
        auto* undo=dlg->findChild<QPushButton*>("pdfSessionUndo");
        auto* redo=dlg->findChild<QPushButton*>("pdfSessionRedo");
        auto* save=dlg->findChild<QPushButton*>("pdfSessionSave");
        if(!canvas||!note||!undo||!redo||!save||!note->isEnabled()){
            check(false,"direct editing controls available");dlg->reject();return;
        }
        auto pressShortcut=[&](QKeySequence::StandardKey key){
            const auto bindings=QKeySequence::keyBindings(key);
            if(bindings.isEmpty()||bindings.first().isEmpty()){check(false,"standard key binding available");return;}
            const auto combo=bindings.first()[0];
            QKeyEvent event(QEvent::KeyPress,int(combo.key()),combo.keyboardModifiers());
            QApplication::sendEvent(canvas,&event);
        };
        auto pressKey=[&](int key,Qt::KeyboardModifiers mods=Qt::NoModifier){
            QKeyEvent event(QEvent::KeyPress,key,mods);QApplication::sendEvent(canvas,&event);
        };
        note->click();
        check(note->isChecked()&&dlg->focusWidget()==canvas,"placement mode focuses page");
        pressKey(Qt::Key_Escape);
        check(!note->isChecked()&&dlg->isVisible()&&dungpdf::fingerprint(source)==hash,"Escape cancels placement without closing or modifying PDF");
        const int beforePage=page->value();
        pressKey(beforePage==1?Qt::Key_PageDown:Qt::Key_PageUp,Qt::ControlModifier);
        check(page->value()==(beforePage==1?2:1),"keyboard navigates document pages");
        pressKey(beforePage==1?Qt::Key_PageUp:Qt::Key_PageDown,Qt::ControlModifier);
        check(page->value()==beforePage,"keyboard returns to previous page");
        // Offscreen Qt may not activate the top-level window after a modal
        // progress dialog. Verify its remembered focus target as well as the UI.
        dlg->activateWindow();canvas->setFocus(Qt::OtherFocusReason);
        QApplication::processEvents();
        pressShortcut(QKeySequence::Find);
        QApplication::processEvents();
        check(!search->isHidden()&&searchToggle->isChecked()&&dlg->focusWidget()==query,
              "find shortcut opens and focuses search");
        searchToggle->click();
        start->click();
        const auto base=file->text();
        if(pdfedit::available()){
            // Locate real PDF text geometry, then drive the production canvas
            // with mouse events rather than calling an internal edit helper.
            const QString word=page->value()==1?QStringLiteral("PAGE ONE"):QStringLiteral("PAGE TWO");
            const auto preview=printrender::previewText(base,page->value(),QSize(1800,2520),word);
            QRectF bounds;
            for(const auto& polygon:preview.matches)bounds=bounds.united(polygon.boundingRect());
            auto* edit=dlg->findChild<QPushButton*>("pdfEditText");
            check(edit&&!bounds.isEmpty(),"Inline PDF edit control and real text bounds");
            if(edit&&!bounds.isEmpty()){
                const auto size=QSizeF(preview.image.size()).scaled(QSizeF(canvas->size()),Qt::KeepAspectRatio);
                const QPointF origin((canvas->width()-size.width())/2,(canvas->height()-size.height())/2);
                auto pixel=[&](QPointF normalized){return origin+QPointF(normalized.x()*size.width(),normalized.y()*size.height());};
                const auto from=pixel(QPointF(qMax(0.,bounds.left()-.002),bounds.center().y()));
                const auto to=pixel(QPointF(qMin(1.,bounds.right()+.002),bounds.center().y()));
                QMouseEvent press(QEvent::MouseButtonPress,from,canvas->mapToGlobal(from.toPoint()),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                QMouseEvent release(QEvent::MouseButtonRelease,to,canvas->mapToGlobal(to.toPoint()),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
                QApplication::sendEvent(canvas,&press);QApplication::sendEvent(canvas,&release);
                check(edit->isEnabled(),"Selected PDF text enables direct editor");
                if(edit->isEnabled())edit->click();
                auto* field=canvas->findChild<QLineEdit*>("pdfInlineTextEditor");
                check(field&&!field->isHidden()&&field->text().contains(word),"Text field is embedded over selected PDF line");
                if(field&&!field->isHidden()){
                    field->setText(QStringLiteral("LOCAL DRAFT"));
                    check(file->text()==base&&dungpdf::fingerprint(base)==hash,"Typing inline draft does not rewrite PDF");
                    check(save->isEnabled(),"Uncommitted inline draft enables Save");
                    const int draftPage=page->value(),draftRow=pageList->currentRow();
                    check(!next->isEnabled()&&!pageList->isEnabled()&&!page->isEnabled()&&!note->isEnabled(),
                          "Unapplied text temporarily locks navigation and destructive mode switches");
                    pageList->setCurrentRow(draftRow==0?1:0);
                    check(pageList->currentRow()==draftRow&&page->value()==draftPage&&!field->isHidden()&&field->text()=="LOCAL DRAFT",
                          "Programmatic page selection cannot discard unapplied text");
                    bool askedClose=false;
                    QTimer closeDraftGuard;
                    QObject::connect(&closeDraftGuard,&QTimer::timeout,dlg,[&]{
                        if(auto* box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){
                            if(auto* button=box->button(QMessageBox::Cancel)){
                                askedClose=true;button->click();
                            }else box->reject();
                        }
                    });
                    closeDraftGuard.start(25);dlg->reject();closeDraftGuard.stop();
                    check(askedClose&&dlg->isVisible()&&!field->isHidden()&&field->text()=="LOCAL DRAFT",
                          "Cancel closing retains unapplied text draft");
                    field->clear();
                    QMetaObject::invokeMethod(field,"returnPressed",Qt::DirectConnection);
                    check(!field->isHidden()&&field->text().isEmpty()&&dungpdf::fingerprint(base)==hash,
                          "Invalid empty replacement retains the inline editor");
                    save->click();
                    check(!field->isHidden()&&save->isEnabled()&&dungpdf::fingerprint(base)==hash,
                          "Save refuses invalid unapplied draft instead of silently exporting old content");
                    field->setText(QStringLiteral("LOCAL DRAFT"));
                    QKeyEvent esc(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                    QApplication::sendEvent(field,&esc);
                    check(field->isHidden()&&!save->isEnabled()&&file->text()==base&&dungpdf::fingerprint(base)==hash,
                          "Escape discards inline draft without mutating source or history");
                    check(pageList->isEnabled()&&page->isEnabled()&&note->isEnabled(),
                          "Discarding local text restores navigation and original tool availability");
                    const auto objects=pdfedit::inspectTextObjects(base,page->value(),hash);
                    const auto hit=std::find_if(objects.objects.cbegin(),objects.objects.cend(),
                        [&](const pdfedit::TextObject& object){return object.text==word;});
                    check(objects.error.isEmpty()&&hit!=objects.objects.cend(),"Real PDFium object available for canvas double click");
                    if(hit!=objects.objects.cend()){
                        const auto center=pixel(hit->bounds.center());
                        QMouseEvent doubleClick(QEvent::MouseButtonDblClick,center,canvas->mapToGlobal(center.toPoint()),
                            Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                        QApplication::sendEvent(canvas,&doubleClick);
                        check(!field->isHidden()&&field->text()==word,"Double click edits whole native text object");
                        QApplication::sendEvent(field,&esc);
                        auto* direct=dlg->findChild<QPushButton*>("pdfDirectEditMode");
                        check(direct&&direct->isEnabled(),"Direct PDF edit mode exposed on toolbar before text selection");
                        if(direct&&direct->isEnabled()){
                            direct->click();
                            QMouseEvent click(QEvent::MouseButtonPress,center,canvas->mapToGlobal(center.toPoint()),
                                Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                            QApplication::sendEvent(canvas,&click);
                            check(direct->isChecked()&&!field->isHidden()&&field->text()==word,
                                  "One click opens native PDF text in direct editing mode");
                            QApplication::sendEvent(field,&esc);QApplication::sendEvent(canvas,&esc);
                            check(!direct->isChecked()&&field->isHidden()&&dungpdf::fingerprint(base)==hash,
                                  "Escape exits direct editing mode without modifying PDF");
                        }
                    }
                }
            }
        }
        if(pdfedit::available()){
            auto stage=[&](int number,const QString& replacement){
                pageList->setCurrentRow(number-1);
                QApplication::processEvents();
                const auto objects=pdfedit::inspectTextObjects(base,number,hash);
                const auto image=printrender::previewText(base,number,QSize(1800,2520),QString()).image;
                if(objects.objects.size()!=1||image.isNull())return false;
                const auto size=QSizeF(image.size()).scaled(QSizeF(canvas->size()),Qt::KeepAspectRatio);
                const auto center=objects.objects.first().bounds.center();
                const QPointF hit((canvas->width()-size.width())/2+center.x()*size.width(),
                    (canvas->height()-size.height())/2+center.y()*size.height());
                QMouseEvent event(QEvent::MouseButtonDblClick,hit,canvas->mapToGlobal(hit.toPoint()),
                    Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(canvas,&event);
                auto* field=canvas->findChild<QLineEdit*>("pdfInlineTextEditor");
                if(!field||field->isHidden())return false;
                field->setText(replacement);
                QMetaObject::invokeMethod(field,"returnPressed",Qt::DirectConnection);
                return field->isHidden()&&save->isEnabled()&&file->text()==base&&dungpdf::fingerprint(base)==hash;
            };
            const QString longer=QStringLiteral("EDIT ONE EXTENDED WORD");
            check(stage(1,longer),"Stage first page in RAM without a PDF rewrite");
            {
                const auto original=pdfedit::inspectTextObjects(base,1,hash);
                const auto image=printrender::previewText(base,1,QSize(1800,2520),QString()).image;
                if(original.objects.size()==1&&!image.isNull()){
                    const auto sourceBounds=original.objects[0].bounds;
                    pdfedit::ObjectChanges changes;changes.text.append({1,"PAGE ONE",longer,sourceBounds.center()});
                    pdfedit::PreviewSource verified;
                    const bool loaded=verified.load(base,hash);
                    const auto rendered=verified.render(changes,1,image.size());
                    const auto expanded=verified.textBounds(changes,1,changes.text[0]);
                    check(loaded&&rendered.error.isEmpty()&&expanded.right()>sourceBounds.right()+.01,
                          "Edited PDF text has native bounds beyond original glyphs");
                    if(expanded.right()>sourceBounds.right()+.01){
                        const auto size=QSizeF(image.size()).scaled(QSizeF(canvas->size()),Qt::KeepAspectRatio);
                        const QPointF normalized((expanded.right()+sourceBounds.right())/2,expanded.center().y());
                        const QPointF hit((canvas->width()-size.width())/2+normalized.x()*size.width(),
                            (canvas->height()-size.height())/2+normalized.y()*size.height());
                        QMouseEvent event(QEvent::MouseButtonDblClick,hit,canvas->mapToGlobal(hit.toPoint()),
                            Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                        QApplication::sendEvent(canvas,&event);
                        auto* field=canvas->findChild<QLineEdit*>("pdfInlineTextEditor");
                        check(field&&!field->isHidden()&&field->text()==longer,
                              "Double click newly extended glyphs reopens current RAM text");
                        if(field&&!field->isHidden()){
                            QKeyEvent esc(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                            QApplication::sendEvent(field,&esc);
                        }
                    }
                }else check(false,"Native expanded text fixture available");
            }
            check(pageList->isEnabled()&&next->isEnabled(),"Page navigation stays enabled with RAM edits");
            check(stage(2,"EDIT TWO"),"Stage second page in same RAM session");
            pageList->setCurrentRow(0);
            check(page->value()==1&&save->isEnabled()&&file->text()==base,"Revisit first draft page without rewriting PDF");
            undo->click();check(save->isEnabled()&&redo->isEnabled(),"Undo second draft preserves first draft");
            undo->click();check(!save->isEnabled()&&redo->isEnabled(),"Undo all drafts returns to clean source");
            redo->click();redo->click();check(save->isEnabled()&&file->text()==base,"Redo restores both RAM edits");
            undo->click();undo->click();
            check(!save->isEnabled()&&dungpdf::fingerprint(base)==hash&&dungpdf::fingerprint(source)==hash,
                  "RAM edit history leaves source and working PDF bytes untouched");
        }
        const auto final=temp.filePath(QStringLiteral("reader-final.pdf"));
        enum class Expected{None,Note,CloseCancel,SaveCancel,Save};
        Expected expected=Expected::None;
        QTimer modal;
        modal.setInterval(25);
        QObject::connect(&modal,&QTimer::timeout,dlg,[&]{
            auto* active=QApplication::activeModalWidget();
            if(!active||active==dlg)return;
            if(qobject_cast<QProgressDialog*>(active))return;
            if(auto* dialog=qobject_cast<QFileDialog*>(active);dialog&&expected==Expected::SaveCancel){
                expected=Expected::None;dialog->reject();return;
            }
            if(auto* input=qobject_cast<QInputDialog*>(active);input&&expected==Expected::Note){
                expected=Expected::None;input->setTextValue(QStringLiteral("Ghi chú kiểm thử"));input->accept();return;
            }
            if(auto* box=qobject_cast<QMessageBox*>(active);box&&expected==Expected::CloseCancel){
                expected=Expected::None;auto* button=box->button(QMessageBox::Cancel);
                if(button){button->click();return;}
            }
            if(auto* dialog=qobject_cast<QFileDialog*>(active);dialog&&expected==Expected::Save){
                expected=Expected::None;
                const QFileInfo target(final);
                dialog->setDirectory(target.absolutePath());
                dialog->selectFile(target.fileName());
                // A visible non-native QFileDialog can retain the previous
                // filename in its editor after selectFile; drive the actual
                // input control just as a user entering the new name would.
                if(auto* editor=dialog->findChild<QLineEdit*>("fileNameEdit"))
                    editor->setText(target.fileName());
                const auto chosen=dialog->selectedFiles();
                const bool exact=chosen.size()==1&&QDir::cleanPath(chosen.first())==QDir::cleanPath(final);
                check(exact,"save dialog resolves requested final filename");
                if(!exact){
                    std::cerr<<"Selected files: "<<chosen.join(" | ").toStdString()
                             <<" expected: "<<final.toStdString()<<std::endl;
                    dialog->reject();return;
                }
                QMetaObject::invokeMethod(dialog,"accept",Qt::DirectConnection);return;
            }
            // Fail instead of hanging CI on any unexpected dialog.
            check(false,"unexpected modal while exercising PDF edit");
            if(auto* dialog=qobject_cast<QDialog*>(active))dialog->reject();
        });
        modal.start();
        note->click();expected=Expected::Note;
        const QPointF point=canvas->rect().center();
        QMouseEvent click(QEvent::MouseButtonPress,point,canvas->mapToGlobal(point.toPoint()),
                          Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(canvas,&click);
        const auto revised=file->text();
        const auto revisedHash=dungpdf::fingerprint(revised);
        check(expected==Expected::None&&revised!=base&&revisedHash.size()==32&&revisedHash!=hash&&undo->isEnabled()&&save->isEnabled(),
              "place real note and stage modified PDF");
        pressShortcut(QKeySequence::Undo);
        check(file->text()==base&&dungpdf::fingerprint(base)==hash&&redo->isEnabled()&&!save->isEnabled(),"undo real note");
        pressShortcut(QKeySequence::Redo);
        check(file->text()==revised&&dungpdf::fingerprint(revised)==revisedHash&&save->isEnabled(),"redo real note");
        expected=Expected::CloseCancel;
        dlg->reject();
        check(expected==Expected::None&&dlg->isVisible()&&file->text()==revised,"cancel close preserves unsaved changes");
        expected=Expected::SaveCancel;save->click();
        check(expected==Expected::None&&dlg->isVisible()&&file->text()==revised&&
              save->isEnabled()&&undo->isEnabled()&&dungpdf::fingerprint(revised)==revisedHash&&
              !QFileInfo::exists(final),"Cancel export preserves current revision and undo history");
        expected=Expected::Save;pressShortcut(QKeySequence::Save);
        check(expected==Expected::None,"save dialog completed");
        check(QFileInfo::exists(final),"final PDF exists at chosen path");
        check(dungpdf::fingerprint(final)==revisedHash,"final PDF bytes match edited revision");
        check(dungpdf::fingerprint(source)==hash,"original PDF bytes unchanged");
        check(QDir::cleanPath(file->text())==QDir::cleanPath(final),"reader switches to exported PDF");
        check(tools->isEnabled()&&cancel->isHidden(),"session exits and tools unlock");
        if(QDir::cleanPath(file->text())!=QDir::cleanPath(final))
            std::cerr<<"Reader source: "<<file->text().toStdString()<<" expected: "<<final.toStdString()<<std::endl;
        modal.stop();
        // If the last step failed, reject an unsaved-close prompt via Discard
        // so the test reports failure rather than blocking indefinitely.
        QTimer closeGuard;
        QObject::connect(&closeGuard,&QTimer::timeout,dlg,[]{
            if(auto* box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){
                if(auto* b=box->button(QMessageBox::Discard))b->click();else box->reject();
            }
        });
        closeGuard.start(25);dlg->reject();closeGuard.stop();
    });
    PdfToolsDialog::run(nullptr,PdfToolsDialog::Search,source);
    return ran&&failures==0?0:1;
}
