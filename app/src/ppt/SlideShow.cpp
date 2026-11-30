#include "SlideShow.h"
#include "SlideNavigation.h"
#include "SimpleEntrance.h"
#include "PptTransition.h"
#include "MorphSceneLoader.h"
#include "../tools/filetools/ZipLite.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QFileInfo>
#include <QFile>
#include <QDir>
#include <QDateTime>
#include <QStandardPaths>
#include <QToolButton>
#include <QMenu>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QHash>
#include <QSet>
#include <iostream>
#include <QToolTip>
#include <QInputDialog>
#include <QStringList>
#include <QPointer>
#include <QCursor>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QLineF>
#include <QScreen>
#include <QWindow>
#include <QRegularExpression>
#include <QString>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace {
// -1 is an inspected slide without a native advance time; -2 means unread.
constexpr int kUnreadNativeTiming=-2;
// The OOXML decoder already verified automatic timing, delays, direction and
// keyframes. When Impress translates a supported effect to different timing
// wrappers, map the original sequence to engine layer hashes by exact effect
// order and visibility target. Never approximate an unknown effect.
bool resolveNativeAutomaticTargets(const QJsonObject& root,const QVector<slideshow::PptxEntrance>& native,
                                    QVector<slideshow::AutomaticEntrance>* out){
    if(!out||native.isEmpty()||native.size()>32)return false;
    QVector<slideshow::AutomaticEntrance> result;QSet<QString> targets;
    int visited=0,mainCount=0;
    auto walk=[&](auto&& self,const QJsonObject& node,int depth)->bool{
        if(depth>24||++visited>512)return false;
        const auto type=node.value("nodeType").toString(),preset=node.value("presetId").toString();
        if(type=="InteractiveSequence")return false;
        if(type=="MainSequence"){if(++mainCount!=1||node.value("children").toArray().size()!=1)return false;}
        if(!preset.isEmpty()||node.contains("presetClass")){
            if(node.value("presetClass").toString()!="Entrance"||result.size()>=native.size())return false;
            const auto& expected=native[result.size()];
            const QString wanted=expected.turnAndGrow?"ooo-entrance-turn-and-grow":
                expected.plan.kind==slideshow::TransitionKind::Fade?"ooo-entrance-fade-in":
                expected.plan.kind==slideshow::TransitionKind::Wipe?"ooo-entrance-wipe":QString();
            if(wanted.isEmpty()||preset!=wanted)return false;
            QString target;int sets=0;
            for(const auto& child:node.value("children").toArray()){
                const auto leaf=child.toObject();
                const auto id=leaf.value("targetElement").toString();
                if(id.isEmpty()||(!target.isEmpty()&&id!=target))return false;
                target=id;
                if(leaf.value("nodeName").toString()=="Set"){
                    if(++sets!=1||leaf.value("attributeName").toString()!="Visibility"||leaf.value("to").toString()!="visible")return false;
                }
            }
            if(sets!=1||target.isEmpty()||targets.contains(target))return false;
            targets.insert(target);
            result.append({target,expected.plan,expected.delayMs,expected.turnAndGrow});
            return true;
        }
        const auto kind=node.value("nodeName").toString();
        if(kind!="Par"&&kind!="Seq")return false;
        const auto children=node.value("children").toArray();
        if(children.isEmpty())return false;
        for(const auto& child:children)if(!child.isObject()||!self(self,child.toObject(),depth+1))return false;
        return true;
    };
    if(!walk(walk,root,0)||mainCount!=1||result.size()!=native.size())return false;
    *out=std::move(result);return true;
}
}

SlideShow::SlideShow(dung::Document* doc, int startPart, QWidget* parent, bool fullscreen, QScreen* targetScreen, int intervalMs, slideshow::SignatureStyle signature)
    : QWidget(parent, Qt::Window), m_signature(signature), m_doc(doc), m_part(startPart), m_count(doc->partCount()), m_intervalMs(intervalMs) {
    m_resizeRender.setSingleShot(true);
    m_resizeRender.setInterval(180);
    connect(&m_resizeRender,&QTimer::timeout,this,[this]{
        // Keep the running slide and its timer intact during window resizing.
        // Existing frames scale immediately in paintEvent. Only re-render a
        // static slide when there is no animation/auto-advance to interrupt.
        if(!m_readyToRender||m_transitionTimer.isActive()||m_advance.isActive()||
           m_entrancePart==m_part)return;
        render();restartAdvance();update();
    });
    m_advance.setSingleShot(true);
    m_advance.setTimerType(Qt::PreciseTimer);
    connect(&m_advance,&QTimer::timeout,this,[this]{
        if(advanceDelay()>0)go(+1);
    });
    m_transitionTimer.setTimerType(Qt::PreciseTimer);
    m_transitionTimer.setInterval(16);
    connect(&m_transitionTimer,&QTimer::timeout,this,[this]{
        if(m_effectPauseAt>=0)return;
        if(effectElapsed()>=m_transitionPlan.durationMs){
            if(m_morphPlayback){
                setProperty("nativeMorphCompleted",m_morphPaintedFrames>0&&!m_morphPaintFailed);
                setProperty("nativeMorphPaintedFrames",m_morphPaintedFrames);
            }
            if(m_automaticPlayback&&property("nativePptxEntranceCount").toInt()>0)
                setProperty("nativePptxEntranceCompleted",true);
            stopTransition();restartAdvance();
        }
        update();
    });
    setAttribute(Qt::WA_DeleteOnClose);
    // Freeze editor interactions while the show uses its document and slide count.
    setWindowModality(Qt::WindowModal);
    setWindowTitle(tr("Trình chiếu"));
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(tr("Trình chiếu PowerPoint"));
    setAccessibleDescription(tr("F1: trợ giúp; F2: điều khiển; F3: dừng hiệu ứng; F4: phát lại Animation; G: chọn slide; L: laser; phím mũi tên: chuyển; Escape: thoát."));
    if (fullscreen) setCursor(Qt::BlankCursor);
    m_doc->documentSize(m_w, m_h);
    for(int i=0;i<m_count;++i) m_visible.append(!hidden(i));
    m_part=slideshow::firstVisible(m_visible,startPart);
    const auto logDir=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/logs";
    if(QDir().mkpath(logDir)){
        m_playbackLog=QDir(logDir).filePath("ppt-playback.jsonl");
        if(QFileInfo(m_playbackLog).size()>2*1024*1024)QFile::remove(m_playbackLog);
    }
    tracePlayback("show-start",QStringLiteral("slides=%1 layers=%2 snapshot=%3").arg(m_count)
        .arg(m_doc->supportsSlideLayers()).arg(m_doc->importSnapshotCurrent()));
    readNativeTiming();
    buildPresenterControls();
    if (fullscreen) {
        if (targetScreen) {
            // Create the native window before assigning its screen, then place it
            // inside that screen's geometry before requesting fullscreen.
            winId();
            if (windowHandle()) windowHandle()->setScreen(targetScreen);
            setGeometry(targetScreen->geometry());
        }
        showFullScreen();
    }
    else { setWindowTitle(tr("Xem trước slide — F1 trợ giúp · G chọn slide · L laser · Esc đóng")); resize(960, 600); show(); }
    m_readyToRender=true;
    render();
    restartAdvance();
    setFocus(Qt::OtherFocusReason);
}

void SlideShow::tracePlayback(const QString& event,const QString& detail){
    if(m_playbackLog.isEmpty())return;
    // No document filename, source XML or slide text in diagnostics.
    const QJsonObject record{{"time",QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        {"slide",m_part+1},{"event",event},{"detail",detail.left(512)}};
    QFile log(m_playbackLog);
    if(log.open(QIODevice::WriteOnly|QIODevice::Append)){
        log.write(QJsonDocument(record).toJson(QJsonDocument::Compact));log.write("\n");
    }
}
void SlideShow::buildPresenterControls(){
    m_presenterControls=new QToolButton(this);
    m_presenterControls->setObjectName("PptPresenterControls");
    m_presenterControls->setText(tr("Điều khiển ▾"));
    m_presenterControls->setToolTip(tr("Điều khiển trình chiếu (F2)"));
    m_presenterControls->setCursor(Qt::ArrowCursor);
    m_presenterControls->setFocusPolicy(Qt::NoFocus);
    m_presenterControls->setStyleSheet("QToolButton{background:#202938;color:white;border:1px solid #64748b;border-radius:7px;padding:7px 12px;} QToolButton:hover{background:#334155;} QToolButton::menu-indicator{image:none;}");
    m_presenterMenu=new QMenu(m_presenterControls);
    m_presenterControls->setMenu(m_presenterMenu);m_presenterControls->setPopupMode(QToolButton::InstantPopup);
    m_controlsHide.setSingleShot(true);m_controlsHide.setInterval(2200);
    connect(&m_controlsHide,&QTimer::timeout,this,[this]{
        if(m_presenterMenu->isVisible()||m_presenterControls->underMouse()){m_controlsHide.start();return;}
        showPresenterControls(false);
    });
    auto action=[this](const QString& name,int key){
        auto* a=m_presenterMenu->addAction(name);
        a->setObjectName(QStringLiteral("PptPresenterAction_%1").arg(key));
        connect(a,&QAction::triggered,this,[this,key]{
            QKeyEvent e(QEvent::KeyPress,key,Qt::NoModifier);
            keyPressEvent(&e);
        });
        return a;
    };
    action(tr("Tiếp theo (→)"),Qt::Key_Right);action(tr("Quay lại (←)"),Qt::Key_Left);
    action(tr("Chọn slide (G)"),Qt::Key_G);action(tr("Slide đầu"),Qt::Key_Home);action(tr("Slide cuối"),Qt::Key_End);
    m_presenterMenu->addSeparator();
    auto* pause=action(tr("Tạm dừng tự chuyển (T)"),Qt::Key_T);
    auto* effectPause=action(tr("Dừng / tiếp tục hiệu ứng (F3)"),Qt::Key_F3);
    effectPause->setCheckable(true);
    auto* replay=action(tr("Phát lại Animation của slide (F4)"),Qt::Key_F4);
    auto* laser=action(tr("Bút laser (L)"),Qt::Key_L);
    auto* pen=action(tr("Bút vẽ (I)"),Qt::Key_I);
    action(tr("Hoàn tác nét vẽ (U)"),Qt::Key_U);action(tr("Xóa nét vẽ (E)"),Qt::Key_E);
    auto* black=action(tr("Màn hình đen (B)"),Qt::Key_B);auto* white=action(tr("Màn hình trắng (W)"),Qt::Key_W);
    for(auto* a:{pause,laser,pen,black,white})a->setCheckable(true);
    m_presenterMenu->addSeparator();
    auto* diagnostic=m_presenterMenu->addAction(tr("Sao chép chẩn đoán hiệu ứng"));
    connect(diagnostic,&QAction::triggered,this,[this]{
        QString detail=tr("Slide %1/%2 | Morph: %3 | Animation: %4 | Log: %5").arg(m_part+1).arg(m_count)
            .arg(property("nativeMorphFailure").toString()).arg(property("nativePptxEntranceFailure").toString()).arg(m_playbackLog);
        QApplication::clipboard()->setText(detail);
        QToolTip::showText(QCursor::pos(),tr("Đã sao chép chẩn đoán"),this);
    });
    action(tr("Trợ giúp (F1)"),Qt::Key_F1);action(tr("Thoát (Esc)"),Qt::Key_Escape);
    connect(m_presenterMenu,&QMenu::aboutToShow,this,[=]{
        pause->setChecked(m_paused);laser->setChecked(m_laserMode);pen->setChecked(m_inkMode);
        effectPause->setEnabled(m_transitionTimer.isActive());effectPause->setChecked(m_effectUserPaused);
        replay->setEnabled(m_entrancePart==m_part&&m_entranceFrames.size()>1);
        black->setChecked(m_blank==1);white->setChecked(m_blank==2);
        // Do not change slide or finish a running effect while the menu is open.
        m_menuOpen=true;m_advance.stop();syncEffectHold();
    });
    connect(m_presenterMenu,&QMenu::aboutToHide,this,[this]{
        m_menuOpen=false;syncEffectHold();m_controlsHide.start();
        QTimer::singleShot(0,this,[this]{restartAdvance();});
    });
    setMouseTracking(true);m_presenterControls->hide();
}
void SlideShow::showPresenterControls(bool visible){
    if(!m_presenterControls)return;
    if(!visible){m_presenterControls->hide();return;}
    m_presenterControls->adjustSize();
    m_presenterControls->move(12,qMax(0,height()-m_presenterControls->height()-12));
    m_presenterControls->show();m_presenterControls->raise();m_controlsHide.start();
}
bool SlideShow::hidden(int part) {
    static const QRegularExpression re(QStringLiteral("\"visible\"\\s*:\\s*\"?0"));
    return QString::fromStdString(m_doc->partInfo(part)).contains(re);
}

void SlideShow::readNativeTiming(){
    m_morphMediaDigest.clear();m_morphMediaPreviews.clear();
    m_morphReplayCache.clear();m_morphReplayHits=0;
    m_staticFrameCache.clear();m_staticFrameHits=0;
    setProperty("nativeStaticFrameHits",0);
    m_morphSceneFailures.clear();m_slideMetadata.clear();
    // The show holds an immutable, modal snapshot. Parse engine metadata once,
    // not repeatedly for each animation, transition and scratch import.
    if(m_doc->supportsSlideLayers()){
        const auto info=QJsonDocument::fromJson(QByteArray::fromStdString(m_doc->presentationInfo())).object();
        for(const auto& item:info.value("slides").toArray()){
            const auto slide=item.toObject();const int index=slide.value("index").toInt(-1);
            if(index>=0&&index<m_count)m_slideMetadata.insert(index,slide);
        }
    }
    setProperty("nativeMorphReplayHits",0);
    m_nativeAdvanceMs.fill(-1,m_count);
    m_nativeMorphMs.fill(-1,m_count);
    if(!m_doc->importSnapshotCurrent())return;
    // Working copy is the exact file loaded by the engine. Do not re-export:
    // LibreOffice can discard extended transition metadata during export.
    const auto path=QString::fromStdString(dung::toUtf8(m_doc->workingCopy()));
    m_heavyDeck=QFileInfo(path).size()>24LL*1024*1024;
    if(!path.endsWith(QLatin1String(".pptx"),Qt::CaseInsensitive))return;
    QString error;
    const auto entries=ppttransition::slideEntries(path,&error);
    if(entries.size()!=m_count)return;
    if(!m_nativePackage.open(path,&error))return;
    m_morphSource=path;m_morphEntries=entries;m_morphObjects.resize(m_count);
    if(const auto* presentation=m_nativePackage.find(QStringLiteral("ppt/presentation.xml"))){
        QByteArray xml;
        if(m_nativePackage.read(*presentation,&xml,&error,4LL*1024*1024))m_nativePageEmu=slideshow::nativePageEmu(xml);
    }
    m_nativeEntrances.resize(m_count);
    // Defer individual slide XML inflation and timing-tree parsing until
    // navigation actually visits the slide. The modal snapshot is immutable.
    m_nativeAdvanceMs.fill(kUnreadNativeTiming,m_count);
    setProperty("nativeTimingSlidesRead",0);
}
bool SlideShow::hasPendingEffects() const {
    return m_entrancePart==m_part&&!m_entranceFrames.isEmpty()&&
           m_entranceStep+1<m_entranceFrames.size();
}
int SlideShow::advanceDelay() const {
    if(m_transitionTimer.isActive()||m_help||m_inkMode||m_menuOpen||m_pickerOpen)return 0;
    if(!m_automaticPlans.isEmpty()&&hasPendingEffects()&&m_entranceStep==0&&
       !m_paused&&!m_blank&&m_digits.isEmpty()&&!m_img.isNull())return 1;
    if(m_intervalMs==0&&m_doc->importSnapshotCurrent()&&!m_paused&&!m_blank&&m_digits.isEmpty()&&!m_img.isNull()&&
       m_part>=0&&m_part<m_nativeAdvanceMs.size()&&slideshow::adjacentVisible(m_visible,m_part,1)>=0)
        return slideshow::nativeAdvanceDelay(m_nativeAdvanceMs[m_part],hasPendingEffects());
    return slideshow::autoAdvanceDelay(m_visible,m_part,m_intervalMs,m_paused,m_blank!=0,
                                       !m_digits.isEmpty(),!m_img.isNull(),hasPendingEffects());
}
void SlideShow::restartAdvance() {
    m_advance.stop();
    const int delay=advanceDelay();
    if(delay>0)m_advance.start(delay);
}

bool SlideShow::previewIncomingTransition(int destination){
    if(destination<0||destination>=m_count||m_part<0||
       slideshow::adjacentVisible(m_visible,m_part,1)!=destination||m_img.isNull())return false;
    m_advance.stop();
    // Inspector preview is an explicit jump, not the ordinary click-to-finish
    // gesture. Finish the preceding effect before starting the new Morph.
    stopTransition();m_blank=0;
    if(m_entrancePart==m_part&&!m_entranceFrames.isEmpty()){
        m_entranceStep=int(m_entranceFrames.size())-1;
        m_img=m_entranceFrames[m_entranceStep];
    }
    // Preserve the preceding slide's already isolated sprites.
    if(m_pptxEntranceScene.valid()){
        m_morphCache=m_pptxEntranceScene;m_morphCachePart=m_part;
    }
    go(+1);
    return m_part==destination;
}
void SlideShow::go(int delta) {
    if(m_blank!=0){m_blank=0;syncEffectHold();update();restartAdvance();return;}
    // A click during a transition finishes it, without skipping content.
    if(m_transitionTimer.isActive()){stopTransition();update();restartAdvance();return;}
    if (m_part < 0 || m_count <= 0) return;
    if(m_entrancePart==m_part&&!m_entranceFrames.isEmpty()){
        const int next=m_entranceStep+delta;
        if(next>=0&&next<m_entranceFrames.size()){
            const QImage previous=m_img;
            m_entranceStep=next;m_img=m_entranceFrames[next];
            if(delta>0&&next==1&&!m_automaticPlans.isEmpty()){
                int span=1;
                for(const auto& e:m_automaticPlans)span=qMax(span,e.delayMs+qMax(1,e.plan.durationMs));
                m_automaticPlayback=true;
                m_transitionPlan={slideshow::TransitionKind::Fade,span,0,0};
                startEffectClock();
            }else if(delta>0&&next-1<m_entrancePlans.size()){
                const auto plan=m_entrancePlans[next-1];
                if(plan.kind!=slideshow::TransitionKind::Cut){
                    if(slideshow::isObjectMotion(plan)){
                        // Motion playback already has verified layer bounds.
                        // Avoid a full-frame pixel scan on each Fly/Zoom click.
                        if(!m_motionLayers.isEmpty()){
                            m_transitionFrom=previous;m_transitionPlan=plan;
                            startEffectClock();
                        }
                    }else{
                        const QRect bounds=slideshow::changedBounds(previous,m_img);
                        if(!bounds.isEmpty()){
                            m_entranceTransitionBounds=bounds;
                            m_entranceTransitionOld=previous.copy(bounds);
                            m_entranceTransitionNew=m_img.copy(bounds);
                            m_transitionFrom=previous;m_transitionPlan=plan;
                            startEffectClock();
                        }
                    }
                }
            }
            update();restartAdvance();return;
        }
    }
    const int p=slideshow::adjacentVisible(m_visible,m_part,delta);
    if(p<0){
        if(delta==1){m_advance.stop();close();} // manual next ends the show
        else restartAdvance();
        return;
    }
    const QImage previous=m_img;
    const int previousPart=m_part;
    if(delta>0&&m_pptxEntranceScene.valid()){
        m_morphCache=m_pptxEntranceScene;m_morphCachePart=previousPart;
    }
    m_part = p;
    render();
    if(delta>0)startTransition(previous,previousPart);
    else if(m_entrancePart==m_part&&!m_entranceFrames.isEmpty()){
        // Returning from the next slide should show all content that has
        // already been presented, not hide it again. Back then steps through
        // the effects in reverse. A direct slide jump still starts fresh.
        m_entranceStep=int(m_entranceFrames.size())-1;
        m_img=m_entranceFrames[m_entranceStep];
    }
    update();
    restartAdvance();
}
qint64 SlideShow::effectElapsed() const {
    const auto raw=m_effectPauseAt>=0?m_effectPauseAt:m_transitionClock.elapsed();
    return qMax<qint64>(0,raw-m_effectPausedTotal);
}
void SlideShow::startEffectClock(){
    m_effectPauseAt=-1;m_effectPausedTotal=0;m_effectUserPaused=false;
    m_transitionClock.start();m_transitionTimer.start();syncEffectHold();
}
void SlideShow::syncEffectHold(){
    if(!m_transitionTimer.isActive())return;
    const bool hold=m_effectUserPaused||m_help||m_blank||m_inkMode||m_menuOpen||m_pickerOpen||!m_digits.isEmpty();
    if(hold&&m_effectPauseAt<0){
        m_effectPauseAt=m_transitionClock.elapsed();m_advance.stop();
    }else if(!hold&&m_effectPauseAt>=0){
        m_effectPausedTotal+=m_transitionClock.elapsed()-m_effectPauseAt;m_effectPauseAt=-1;
    }
}
void SlideShow::toggleEffectPause(){
    if(!m_transitionTimer.isActive())return;
    m_effectUserPaused=!m_effectUserPaused;syncEffectHold();
    tracePlayback(m_effectUserPaused?"effect-paused":"effect-resumed");
    update();
}
void SlideShow::replaySlide(){
    if(m_part<0||m_part>=m_count||m_entrancePart!=m_part||m_entranceFrames.size()<2)return;
    m_advance.stop();stopTransition();m_blank=0;m_digits.clear();
    // Restart existing prepared entrance frames without reimporting the deck.
    m_entranceStep=0;m_img=m_entranceFrames.first();
    setProperty("nativePptxEntranceCompleted",false);
    update();restartAdvance();
}
void SlideShow::stopTransition(){
    m_effectPauseAt=-1;m_effectPausedTotal=0;m_effectUserPaused=false;
    m_transitionTimer.stop();m_transitionFrom={};m_transitionPlan={};m_automaticPlayback=false;
    m_morphPlayback=false;m_morphFrom={};m_morphTo={};m_morphPaintPlan={};
    setProperty("nativeMorphActive",false);
    m_entranceTransitionBounds={};m_entranceTransitionOld={};m_entranceTransitionNew={};
}
bool SlideShow::morphScene(int part,bool initial,slideshow::MorphScene* scene,QString* error){
    if(!scene||!m_doc->importSnapshotCurrent()||m_w<=0||m_h<=0||part<0||part>=m_morphEntries.size())return false;
    // Reuse the previous destination sprites on the next transition. Only
    // visibility changes after its entrances have played.
    if(initial&&part==m_part&&m_pptxEntranceScene.valid()){
        *scene=m_pptxEntranceScene;return true;
    }
    if(!initial&&part==m_morphCachePart&&m_morphCache.valid()){
        *scene=m_morphCache;
        for(int i=0;i<scene->objects.size();++i)scene->visible[i]=!scene->objects[i].hidden;
        return true;
    }
    const int width=m_layerSize.width(),height=m_layerSize.height();
    if(width<=0||height<=0)return false;
    const auto replayKey=QStringLiteral("%1:%2:%3").arg(part).arg(width).arg(height);
    if(const auto* cached=m_morphReplayCache.object(replayKey)){
        *scene=*cached;
        if(!initial)for(int i=0;i<scene->objects.size();++i)scene->visible[i]=!scene->objects[i].hidden;
        setProperty("nativeMorphReplayHits",++m_morphReplayHits);
        return true;
    }
    if(m_morphSceneFailures.contains(replayKey)){
        if(error)*error=m_morphSceneFailures.value(replayKey);
        setProperty("nativeMorphFailureCacheHits",++m_sceneFailureHits);return false;
    }
    auto failScene=[&](const QString& reason){
        if(m_morphSceneFailures.size()>=128)m_morphSceneFailures.clear();
        m_morphSceneFailures.insert(replayKey,reason);if(error)*error=reason;return false;
    };
    auto& objects=m_morphObjects[part];
    if(objects.isEmpty()){
        QByteArray xml;
        const auto* entry=m_nativePackage.find(m_morphEntries[part]);
        if(!entry||!m_nativePackage.read(*entry,&xml,error,32LL*1024*1024))return failScene(tr("Không đọc được XML của slide"));
        // Keep relationship IDs slide-local, but reuse media by package path
        // for the lifetime of this immutable slideshow snapshot.
        if(m_morphMediaDigest.size()>=512||m_morphMediaPreviews.size()>=512){
            m_morphMediaDigest.clear();m_morphMediaPreviews.clear();
        }
        QHash<QString,slideshow::MorphMediaPreview> previews;
        const auto keys=slideshow::morphMediaKeys(m_nativePackage,m_morphEntries[part],m_morphMediaDigest,&previews,&m_morphMediaPreviews);
        if(!slideshow::morphObjects(xml,&objects,keys,previews))return failScene(tr("Không đọc đủ hình học đối tượng Morph"));
    }
    const QSizeF page=m_nativePageEmu.isValid()&&!m_nativePageEmu.isEmpty()?
        m_nativePageEmu:QSizeF(qreal(m_w)*635.0,qreal(m_h)*635.0);
    // Store canonical initial visibility only; completing an entrance
    // changes a returned copy, never the cached verified scene.
    slideshow::MorphScene loaded;
    QElapsedTimer prep;prep.start();setProperty("nativeMorphSceneLoads",++m_sceneLoads);
    const auto hash=m_slideMetadata.value(part).value("hash").toString();
    if(!slideshow::loadMorphScene(*m_doc,m_morphSource,m_morphEntries[part],part,page,objects,true,
                                  width,height,&loaded,error,hash)){
        const auto reason=error&&!error->isEmpty()?*error:tr("Không dựng được các lớp Morph");
        std::cerr<<"Morph prepare failed slide "<<part+1<<" ms="<<prep.elapsed()<<" "<<reason.toStdString()<<std::endl;
        return failScene(reason);
    }
    setProperty("nativeMorphLastPreparationMs",prep.elapsed());
    std::cerr<<"Morph scene slide "<<part+1<<" ms="<<prep.elapsed()<<" "<<width<<"x"<<height<<std::endl;
    qint64 bytes=loaded.background.sizeInBytes()+loaded.nativeInitial.sizeInBytes()+loaded.nativeFinal.sizeInBytes();
    for(const auto& sprite:loaded.sprites)bytes+=sprite.image.sizeInBytes();
    const qint64 cost=qMax<qint64>(1,(bytes+1023)/1024);
    if(cost<=m_morphReplayCache.maxCost())
        m_morphReplayCache.insert(replayKey,new slideshow::MorphScene(loaded),qsizetype(cost));
    *scene=std::move(loaded);
    if(!initial)for(int i=0;i<scene->objects.size();++i)scene->visible[i]=!scene->objects[i].hidden;
    return true;
}
bool SlideShow::prepareMorph(int previousPart,const QImage& previous){
    if(m_part<0||m_part>=m_nativeMorphMs.size()||m_nativeMorphMs[m_part]<=0||!m_doc->importSnapshotCurrent())return false;
    auto fallback=[this](const QString& reason){
        setProperty("nativeMorphFailure",reason);
        tracePlayback("morph-fallback",reason);
        if(!isFullScreen())setWindowTitle(tr("Xem trước · Slide %1/%2 · Morph chưa chạy: %3").arg(m_part+1).arg(m_count).arg(reason));
        std::cerr<<"Morph fallback slide "<<m_part+1<<": "<<reason.toStdString()<<std::endl;
        return false;
    };
    QString error;
    slideshow::MorphScene from,to;
    if(!morphScene(previousPart,false,&from,&error)||!morphScene(m_part,true,&to,&error))
        return fallback(error.isEmpty()?tr("Không lấy đủ đối tượng từ engine"):error);
    const auto pairs=slideshow::matchMorphObjects(from.objects,to.objects);
    int movingPairs=0;
    for(const auto& pair:pairs){
        if(pair.from<0||pair.to<0||!from.visible[pair.from]||!to.visible[pair.to])continue;
        const auto& a=from.objects[pair.from];const auto& b=to.objects[pair.to];
        if(a.bounds!=b.bounds||a.rotation!=b.rotation)++movingPairs;
    }
    setProperty("nativeMorphMovingPairs",movingPairs);
    const auto paintPlan=slideshow::prepareMorphPaint(from,to,pairs);
    if(!paintPlan.valid)return fallback(tr("Không xác minh được cặp đối tượng"));
    // Reject any unreliable layer mapping, missing objects or background.
    // A native static frame is the independent endpoint reference.
    auto matchesEndpoint=[&](const QImage& reference,qreal progress){
        const QSize testSize(192,108);
        QImage composed(testSize,QImage::Format_ARGB32_Premultiplied);composed.fill(Qt::black);
        QPainter painter(&composed);
        const bool ok=slideshow::paintMorph(painter,QRectF(QPointF(0,0),QSizeF(testSize)),from,to,paintPlan,progress);
        painter.end();
        if(!ok||reference.isNull())return false;
        const auto expected=reference.scaled(testSize,Qt::IgnoreAspectRatio,Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        qint64 total=0;int severe=0;
        for(int y=0;y<testSize.height();++y){
            const auto* a=reinterpret_cast<const QRgb*>(composed.constScanLine(y));
            const auto* b=reinterpret_cast<const QRgb*>(expected.constScanLine(y));
            for(int x=0;x<testSize.width();++x){
                if(a[x]==b[x])continue;
                const int d=qMax(qAbs(qRed(a[x])-qRed(b[x])),qMax(qAbs(qGreen(a[x])-qGreen(b[x])),qAbs(qBlue(a[x])-qBlue(b[x]))));
                total+=d;if(d>64)++severe;
            }
        }
        const int count=testSize.width()*testSize.height();
        return total<=12LL*count&&severe*10<=count;
    };
    if(!matchesEndpoint(previous,0)||!matchesEndpoint(m_img,1))
        return fallback(tr("Hình đầu hoặc cuối không khớp slide gốc"));
    m_morphFrom=std::move(from);m_morphTo=std::move(to);m_morphPaintPlan=paintPlan;
    m_morphCache=m_morphTo;m_morphCachePart=m_part;
    m_morphPlayback=true;m_morphPaintedFrames=0;m_morphPaintFailed=false;
    setProperty("nativeMorphPaintedFrames",0);
    setProperty("nativeMorphActive",true);
    tracePlayback("morph-start",QStringLiteral("pairs=%1 moving=%2 duration=%3").arg(pairs.size()).arg(movingPairs).arg(m_nativeMorphMs[m_part]));
    if(!isFullScreen())setWindowTitle(tr("Xem trước · Slide %1/%2 · Morph %3 ms").arg(m_part+1).arg(m_count).arg(m_nativeMorphMs[m_part]));
    m_transitionPlan={slideshow::TransitionKind::Fade,m_nativeMorphMs[m_part],0,0};
    startEffectClock();
    std::cerr<<"Morph ready slide "<<m_part+1<<" pairs="<<pairs.size()<<std::endl;
    return true;
}
void SlideShow::startTransition(const QImage& previous,int previousPart){
    if(previous.isNull()||m_img.isNull())return;
    if(m_signature==slideshow::SignatureStyle::Native&&prepareMorph(previousPart,previous))return;
    if(previous==m_img)return;
    if(m_signature!=slideshow::SignatureStyle::Native)m_transitionPlan=slideshow::signaturePlan(m_signature);
    else{
        m_transitionPlan=slideshow::transitionPlan(m_slideMetadata.value(m_part));
    }
    // Native Morph fallback remains explicitly a Fade, with the source
    // duration. Never count it as a completed Morph.
    if(m_signature==slideshow::SignatureStyle::Native&&m_part>=0&&m_part<m_nativeMorphMs.size()&&m_nativeMorphMs[m_part]>0)
        m_transitionPlan={slideshow::TransitionKind::Fade,m_nativeMorphMs[m_part],0,0};
    if(m_transitionPlan.kind==slideshow::TransitionKind::Cut)return;
    m_transitionFrom=previous;startEffectClock();
}

void SlideShow::render() {
    m_resizeRender.stop();
    stopTransition();
    m_inking=false;
    if(m_inkPart!=m_part){m_ink.clear();m_inkPart=m_part;}
    const int previousStep=m_entrancePart==m_part?m_entranceStep:0;
    resetEntrance();
    m_img = QImage();
    setProperty("nativePptxEntranceCount",0);
    setProperty("nativeEntranceRetainedBytes",0);
    setProperty("nativePptxEntranceFailure",QString());
    setProperty("nativePptxEntranceCompleted",false);
    setProperty("nativeMorphCompleted",false);
    setProperty("nativeMorphMovingPairs",0);
    setProperty("nativeMorphPaintedFrames",0);
    setProperty("nativeMorphActive",false);
    setProperty("nativeMorphFailure",QString());
    setProperty("presentedSlide",m_part+1);
    if(!isFullScreen())setWindowTitle(tr("Xem trước · Slide %1/%2 · F1 trợ giúp · Esc đóng").arg(m_part+1).arg(m_count));
    if(m_w<=0||m_h<=0)m_doc->documentSize(m_w,m_h);
    if(qEnvironmentVariableIsSet("DUNG_PPT_LAYER_TRACE"))
        std::cerr<<"Render part="<<m_part<<" count="<<m_count<<" doc="<<m_w<<"x"<<m_h<<" window="<<width()<<"x"<<height()<<std::endl;
    if (m_part < 0 || m_part >= m_count || m_w <= 0 || m_h <= 0 ||
        m_w > std::numeric_limits<int>::max() || m_h > std::numeric_limits<int>::max() ||
        width() <= 0 || height() <= 0) return;
    // Resolve the current slide before preparing its entrances, transition
    // or auto-advance. Cache both successful and failed reads for this show.
    if(m_part<m_nativeAdvanceMs.size()&&m_nativeAdvanceMs[m_part]==kUnreadNativeTiming){
        m_nativeAdvanceMs[m_part]=-1;
        QString error;QByteArray xml;
        const auto* entry=m_nativePackage.find(m_morphEntries[m_part]);
        if(entry&&m_nativePackage.read(*entry,&xml,&error,32LL*1024*1024)){
            const auto timing=slideshow::nativeSlideTiming(xml);
            m_nativeAdvanceMs[m_part]=timing.advanceMs;
            m_nativeMorphMs[m_part]=timing.morphMs;
            const bool decoded=slideshow::pptxAutomaticEntrances(xml,&m_nativeEntrances[m_part]);
            tracePlayback("native-timing",QStringLiteral("morph=%1 advance=%2 automatic=%3 count=%4")
                .arg(timing.morphMs).arg(timing.advanceMs).arg(decoded).arg(m_nativeEntrances[m_part].size()));
        }
        setProperty("nativeTimingSlidesRead",property("nativeTimingSlidesRead").toInt()+1);
    }
    // Bound the backing bitmap even on high-DPI/large multi-monitor setups.
    const qreal dpr = devicePixelRatioF();
    // Large image-heavy presentations do not need a 4K CPU tile for each
    // transition. Keep source assets intact; only cap the transient playback bitmap.
    const double cap=m_heavyDeck?1280.0:4096.0;
    const double s = std::min({width() * dpr / m_w, height() * dpr / m_h,
                               cap / m_w, cap / m_h});
    if (!std::isfinite(s) || s <= 0) return;
    const int pw = std::max(1, int(m_w * s)), ph = std::max(1, int(m_h * s));
    const auto layerSize=QSize(pw,ph).scaled(QSize(1280,1280),Qt::KeepAspectRatio);
    // Stable proportional raster size: don't derive the cache key from a
    // previous native frame, which may have a different returned size.
    const QSize bounded(qMax(1,qMin(pw,layerSize.width())),qMax(1,qMin(ph,layerSize.height())));
    if(m_layerSize!=bounded){m_layerSize=bounded;m_morphCache={};m_morphCachePart=-1;}
    // Prefer native layers for supported animations; avoid allocating a
    // potentially 4K static bitmap that would immediately be discarded.
    // Diagnostic switch lets the integration test exercise the real
    // original-layer recovery path without a deliberately broken PPTX.
    const bool testOriginalLayers=qEnvironmentVariableIsSet("DUNG_PPT_TEST_ORIGINAL_LAYERS");
    if((!testOriginalLayers&&preparePptxEntrance())||prepareEntrance()){
        m_entranceStep=qBound(0,previousStep,int(m_entranceFrames.size())-1);
        m_img=m_entranceFrames[m_entranceStep];
        return;
    }
    // Static fallback only: never substitute a cached bitmap for an
    // entrance or Morph scene. Require the immutable import snapshot.
    const bool cacheable=m_doc->importSnapshotCurrent();
    const auto frameKey=QStringLiteral("%1:%2:%3").arg(m_part).arg(pw).arg(ph);
    if(cacheable){
        if(const auto* cached=m_staticFrameCache.object(frameKey)){
            m_img=*cached;
            setProperty("nativeStaticFrameHits",++m_staticFrameHits);
            setProperty("nativeStaticRenderMs",0);
            return;
        }
    }else m_staticFrameCache.clear();
    QElapsedTimer raster;raster.start();
    m_img = QImage(pw, ph, QImage::Format_ARGB32_Premultiplied);
    if(m_img.isNull())return;
    m_img.fill(Qt::white);
    if(!m_doc->paintPartTile(m_img.bits(), m_part, pw, ph, 0, 0, int(m_w), int(m_h))){
        m_img=QImage(); // Stop autoplay; paintEvent shows a render-unavailable message.
        return;
    }
    setProperty("nativeStaticRenderMs",raster.elapsed());
    if(cacheable&&m_doc->importSnapshotCurrent()){
        const auto cost=qMax<qint64>(1,(m_img.sizeInBytes()+1023)/1024);
        if(cost<=m_staticFrameCache.maxCost())
            m_staticFrameCache.insert(frameKey,new QImage(m_img),qsizetype(cost));
    }
}
void SlideShow::resetEntrance(){
    m_entranceFrames.clear();m_entrancePlans.clear();m_automaticPlans.clear();m_motionLayers.clear();m_entranceStep=0;m_entrancePart=-1;
    m_pptxEntranceScene={};m_pptxEntrancePlans.clear();
}
bool SlideShow::preparePptxEntrance(){
    if(m_part<0||m_part>=m_nativeEntrances.size()||m_nativeEntrances[m_part].isEmpty()||
       !m_doc->supportsSlideLayers()||!m_doc->importSnapshotCurrent())return false;
    slideshow::MorphScene scene;QString error;
    if(!morphScene(m_part,true,&scene,&error)){
        setProperty("nativePptxEntranceFailure",error);
        tracePlayback("animation-fallback",error);
        std::cerr<<"Native PPTX animation fallback slide "<<m_part+1<<": "<<error.toStdString()<<std::endl;
        return false;
    }
    QHash<unsigned,slideshow::PptxEntrance> plans;
    QVector<slideshow::AutomaticEntrance> timers;
    for(const auto& e:m_nativeEntrances[m_part]){
        plans.insert(e.shapeId,e);
        timers.append({QString::number(e.shapeId),e.plan,e.delayMs,e.turnAndGrow});
    }
    QSet<unsigned> resolved;
    for(int i=0;i<scene.objects.size();++i){
        const auto& object=scene.objects[i];
        if(plans.contains(object.shapeId)){
            if(scene.visible[i]||object.hidden)return false;
            resolved.insert(object.shapeId);
        }else if(scene.visible[i]==object.hidden)return false;
    }
    if(resolved.size()!=plans.size())return false;
    // Start and end with native original pixels, not the reconstructed
    // sprite frames. The loader has already verified both endpoints.
    QVector<QImage> frames{scene.nativeInitial,scene.nativeFinal};
    if(frames[0].isNull()||frames[1].isNull())return false;
    if(frames[0]==frames[1])return false;
    m_pptxEntranceScene=std::move(scene);m_pptxEntrancePlans=std::move(plans);
    m_automaticPlans=std::move(timers);
    m_entranceFrames=std::move(frames);m_entranceStep=0;m_entrancePart=m_part;
    // Share the isolated textures between entrance and Morph preparation.
    setProperty("nativePptxEntranceCount",int(m_pptxEntrancePlans.size()));
    tracePlayback("automatic-entrances",QString::number(m_pptxEntrancePlans.size()));
    std::cerr<<"Native PPTX automatic entrances slide "<<m_part+1<<" count="<<m_pptxEntrancePlans.size()<<std::endl;
    return true;
}
void SlideShow::paintPptxEntrance(QPainter& painter,const QRectF& slide,int elapsedMs){
    const auto& scene=m_pptxEntranceScene;
    painter.save();painter.setClipRect(slide,Qt::IntersectClip);
    // Match the native scene compositor even when the background has alpha.
    painter.fillRect(slide,Qt::white);
    painter.drawImage(slide,scene.background);
    for(int i=0;i<scene.objects.size();++i){
        const auto& o=scene.objects[i];
        if(o.hidden)continue;
        const auto it=m_pptxEntrancePlans.constFind(o.shapeId);
        slideshow::MorphPose pose{o.bounds,o.rotation,1};
        if(it==m_pptxEntrancePlans.cend()){
            if(scene.visible[i])slideshow::paintMorphSprite(painter,slide,scene.pageEmu,scene.sprites[i],pose,o.flipH,o.flipV,1);
            continue;
        }
        const auto& e=it.value();
        if(elapsedMs<e.delayMs)continue;
        const qreal progress=qBound(qreal(0),qreal(elapsedMs-e.delayMs)/qMax(1,e.plan.durationMs),qreal(1));
        painter.save();
        qreal opacity=1;
        if(e.turnAndGrow){
            const auto center=pose.bounds.center();
            pose.bounds.setSize(pose.bounds.size()*progress);pose.bounds.moveCenter(center);
            pose.rotation+=90*(1-progress);opacity=progress;
        }else if(e.plan.kind==slideshow::TransitionKind::Fade)opacity=progress;
        else if(e.plan.kind==slideshow::TransitionKind::Wipe&&progress<1){
            const qreal sx=slide.width()/scene.pageEmu.width(),sy=slide.height()/scene.pageEmu.height();
            // Clip in object-local coordinates, including the sprite's
            // native painted extent (text overflow and shadow).
            const auto originalTransform=painter.worldTransform();
            painter.translate(slide.topLeft());painter.scale(sx,sy);
            painter.translate(pose.bounds.center());painter.rotate(pose.rotation);
            painter.scale(o.flipH?-1:1,o.flipV?-1:1);
            const auto local=scene.sprites[i].localRect;
            QRectF clip((local.x()-.5)*pose.bounds.width(),(local.y()-.5)*pose.bounds.height(),
                        local.width()*pose.bounds.width(),local.height()*pose.bounds.height());
            if(e.plan.dx){clip.setWidth(clip.width()*progress);if(e.plan.dx>0)clip.moveRight((local.right()-.5)*pose.bounds.width());}
            else{clip.setHeight(clip.height()*progress);if(e.plan.dy>0)clip.moveBottom((local.bottom()-.5)*pose.bounds.height());}
            painter.setClipRect(clip,Qt::IntersectClip);
            // Restore only the transform, retaining the device-space clip.
            painter.setWorldTransform(originalTransform);
        }
        slideshow::paintMorphSprite(painter,slide,scene.pageEmu,scene.sprites[i],pose,o.flipH,o.flipV,opacity);
        painter.restore();
    }
    painter.restore();
}
bool SlideShow::prepareEntrance(){
    // Avoid native layer API for unsupported animation trees.
    if(!m_doc->supportsSlideLayers())return false;
    const bool trace=qEnvironmentVariableIsSet("DUNG_PPT_LAYER_TRACE");
    if(trace)std::cerr<<"Entrance prepare part="<<m_part<<" image="<<m_layerSize.width()<<"x"<<m_layerSize.height()<<std::endl;
    const auto slide=m_slideMetadata.value(m_part);
    const auto root=slide.value("animations").toObject().value("root").toObject();
    QVector<slideshow::ClickEntrance> entrancePlans;
    QVector<slideshow::AutomaticEntrance> autoPlans;
    // Use verified original OOXML timing first: the importer can normalize
    // effect delay/direction or turn-and-grow into a different representation.
    bool automatic=false;
    if(m_part>=0&&m_part<m_nativeEntrances.size()&&!m_nativeEntrances[m_part].isEmpty())
        automatic=resolveNativeAutomaticTargets(root,m_nativeEntrances[m_part],&autoPlans);
    if(!automatic)automatic=slideshow::findAutomaticEntrances(root,&autoPlans);
    if(automatic){
        for(const auto& e:autoPlans)entrancePlans.append(slideshow::ClickEntrance{e.target,e.plan});
    }else if(!slideshow::findEntrancePlans(root,&entrancePlans)){
        if(trace)std::cerr<<"Entrance metadata not supported"<<std::endl;
        if(!root.isEmpty()){
            const auto reason=tr("Cấu trúc Animation chưa được bộ phát hỗ trợ");
            setProperty("nativePptxEntranceFailure",reason);tracePlayback("animation-unsupported",reason);
        }
        return false;
    }
    QStringList targets;for(const auto& entry:entrancePlans)targets.append(entry.target);
    const int frameCount=automatic?2:int(targets.size())+1;
    const auto hash=slide.value("hash").toString();
    dung::Document::SlideLayers layers;
    if(!m_doc->renderSlideLayers(m_part,hash.toStdString(),m_layerSize.width(),m_layerSize.height(),layers)){
        if(trace)std::cerr<<"Native slide renderer failed"<<std::endl;
        return false;
    }
    if(trace)std::cerr<<"Native layers "<<layers.width<<"x"<<layers.height<<" rgba="<<layers.rgba<<" count="<<layers.layers.size()<<std::endl;
    // Log all synthetic-fixture metadata before applying conservative policy.
    if(trace)for(const auto& layer:layers.layers)std::cerr<<layer.json<<" bytes="<<layer.pixels.size()<<std::endl;
    if(layers.width<=0||layers.height<=0||layers.width>1280||layers.height>1280||
       qint64(layers.width)*layers.height*4*frameCount>64LL*1024*1024)return false;
    QVector<QImage> frames;
    for(int step=0;step<frameCount;++step){
        QImage frame(layers.width,layers.height,QImage::Format_ARGB32_Premultiplied);
        if(frame.isNull())return false;
        frame.fill(Qt::white);frames.append(std::move(frame));
    }
    const bool needMotion=automatic||std::any_of(entrancePlans.cbegin(),entrancePlans.cend(),[](const auto& e){return slideshow::isObjectMotion(e.plan);});
    QVector<MotionLayer> retained;
    qint64 retainedBytes=qint64(layers.width)*layers.height*4*frames.size();
    bool motionMemoryOk=true;
    auto draw=[&](const QImage& image,int first){
        if(needMotion&&motionMemoryOk){
            // Adjacent static layers can be composited once, never across
            // an animated target. This retains their exact z-order.
            if(automatic&&first==0&&!retained.isEmpty()&&retained.last().firstStep==0){
                QPainter merge(&retained.last().bitmap);
                merge.drawImage(0,0,image);
            }else{
                QRect bounds;
                const bool motion=first>0&&slideshow::isObjectMotion(entrancePlans[first-1].plan);
                if(first>0&&(automatic||motion))bounds=slideshow::morphAlphaBounds(image);
                const bool crop=automatic&&first>0&&!motion;
                // An entirely transparent automatic target is a timed no-op,
                // not a reason to discard the other visible entrances.
                if(!(crop&&bounds.isEmpty())){
                    if(first>0&&motion&&bounds.isEmpty())motionMemoryOk=false;
                    const auto size=crop?bounds.size():image.size();
                    retainedBytes+=qint64(size.width())*size.height()*4;
                    if(retainedBytes>64LL*1024*1024)motionMemoryOk=false;
                    if(motionMemoryOk){
                        auto bitmap=crop?image.copy(bounds):image.copy();
                        if(bitmap.isNull())motionMemoryOk=false;
                        else retained.append(MotionLayer{std::move(bitmap),first,bounds,crop});
                    }
                }
            }
        }
        for(int step=automatic&&first>0?1:first;step<frames.size();++step){
            QPainter painter(&frames[step]);painter.drawImage(0,0,image);
        }
    };
    // TextFields are rendered separately, before their master placeholders.
    // A placeholder with no matching field bitmap represents a hidden field.
    // Resolve visible fields at their original z-order, not as top overlays.
    QHash<QString,const dung::Document::SlideLayer*> fields;
    QSet<QString> usedFields;
    const auto bytes=size_t(layers.width)*layers.height*4;
    auto parse=[](const dung::Document::SlideLayer& layer){
        return QJsonDocument::fromJson(QByteArray::fromStdString(layer.json)).object();
    };
    auto imageOf=[&](const dung::Document::SlideLayer& layer){
        return QImage(layer.pixels.data(),layers.width,layers.height,layers.width*4,
                      layers.rgba?QImage::Format_RGBA8888_Premultiplied:QImage::Format_ARGB32_Premultiplied);
    };
    for(const auto& layer:layers.layers){
        const auto o=parse(layer);
        if(o.value("slideHash").toString()!=hash)return false;
        if(o.value("group").toString()!="TextFields")continue;
        const auto content=o.value("content").toObject();
        const auto fieldHash=content.value("hash").toString();
        if(fieldHash.isEmpty()||fields.contains(fieldHash)||layer.pixels.size()!=bytes)return false;
        fields.insert(fieldHash,&layer);
    }
    QSet<QString> animatedTargets;bool background=false;
    for(const auto& layer:layers.layers){
        const auto o=parse(layer);
        const auto type=o.value("type").toString(),group=o.value("group").toString();
        const auto content=o.value("content").toObject();
        if(group=="TextFields")continue;
        if(group=="MasterPage"&&type=="placeholder"){
            const auto fieldHash=content.value("hash").toString(),fieldType=content.value("type").toString();
            if(fieldHash.isEmpty()||!layer.pixels.empty()||usedFields.contains(fieldHash))return false;
            usedFields.insert(fieldHash);
            const auto* field=fields.value(fieldHash,nullptr);
            if(field){
                if(parse(*field).value("content").toObject().value("type").toString()!=fieldType)return false;
                draw(imageOf(*field),0);
            }else if(fieldType!="DateTime"&&fieldType!="Footer"&&fieldType!="SlideNumber"){
                // Unknown missing field: refuse rather than silently lose content.
                return false;
            }
            continue;
        }
        if(layer.pixels.size()!=bytes||(type!="bitmap"&&type!="animated")){
            if(trace)std::cerr<<"Unsupported native layer type or size "<<type.toStdString()<<" "<<group.toStdString()<<std::endl;
            return false;
        }
        if(group=="Background")background=true;
        if(group!="Background"&&group!="MasterPage"&&group!="DrawPage")return false;
        const auto img=imageOf(layer);
        if(type=="animated"){
            const auto target=content.value("hash").toString();
            const int step=targets.indexOf(target);
            if(group!="DrawPage"||step<0||animatedTargets.contains(target)||
               !content.value("initVisible").isBool()||content.value("initVisible").toBool()){
                if(trace)std::cerr<<"Native animation target or visibility mismatch "<<target.toStdString()<<std::endl;
                return false;
            }
            animatedTargets.insert(target);draw(img,step+1);
        }else draw(img,0);
    }
    for(auto it=fields.constBegin();it!=fields.constEnd();++it)if(!usedFields.contains(it.key()))return false;
    if(!background||animatedTargets.size()!=targets.size())return false;
    for(int step=1;step<frames.size();++step)if(frames[step]==frames[step-1])return false;
    if(needMotion&&!motionMemoryOk)return false;
    if(automatic){
        m_automaticPlans=std::move(autoPlans);
        // This path uses original layers, so animation can still play even
        // when full off-slide sprite reconstruction fails for Morph.
        if(m_part>=0&&m_part<m_nativeEntrances.size()&&!m_nativeEntrances[m_part].isEmpty()){
            setProperty("nativePptxEntranceCount",int(m_automaticPlans.size()));
            setProperty("nativePptxEntranceFailure",QString());
            tracePlayback("automatic-original-layers",QString::number(m_automaticPlans.size()));
        }
    }
    else for(const auto& entry:entrancePlans)m_entrancePlans.append(entry.plan);
    m_motionCanvasSize=QSize(layers.width,layers.height);
    m_motionLayers=std::move(retained);
    setProperty("nativeEntranceRetainedBytes",retainedBytes);
    m_entranceFrames=std::move(frames);m_entranceStep=0;m_entrancePart=m_part;
    return true;
}

void SlideShow::paintAutomaticEntrance(QPainter& painter,const QRectF& slide,int elapsedMs){
    if(m_pptxEntranceScene.valid()){
        paintPptxEntrance(painter,slide,elapsedMs);return;
    }
    painter.save();painter.setClipRect(slide,Qt::IntersectClip);painter.fillRect(slide,Qt::white);
    for(const auto& layer:m_motionLayers){
        if(layer.firstStep==0){painter.drawImage(slide,layer.bitmap);continue;}
        if(layer.firstStep<1||layer.firstStep>m_automaticPlans.size()||m_motionCanvasSize.isEmpty())continue;
        const auto& e=m_automaticPlans.at(layer.firstStep-1);
        if(elapsedMs<e.delayMs)continue;
        const qreal progress=qBound(qreal(0),qreal(elapsedMs-e.delayMs)/qMax(1,e.plan.durationMs),qreal(1));
        const qreal sx=slide.width()/m_motionCanvasSize.width(),sy=slide.height()/m_motionCanvasSize.height();
        const QRectF region(slide.left()+layer.bounds.x()*sx,slide.top()+layer.bounds.y()*sy,
                            layer.bounds.width()*sx,layer.bounds.height()*sy);
        const QRectF sourceRect(layer.cropped?layer.bitmap.rect():layer.bounds);
        if(progress>=1||e.plan.kind==slideshow::TransitionKind::Cut){
            painter.drawImage(layer.cropped?region:slide,layer.bitmap);continue;
        }
        if(slideshow::isObjectMotion(e.plan)){
            slideshow::paintMotionLayer(painter,slide,layer.bitmap,layer.bounds,e.plan,progress);continue;
        }
        if(e.turnAndGrow){
            painter.save();
            painter.translate(region.center());
            painter.rotate(90*(1-progress));
            painter.scale(progress,progress);
            painter.setOpacity(progress);
            painter.drawImage(QRectF(-region.width()/2,-region.height()/2,region.width(),region.height()),
                              layer.bitmap,sourceRect);
            painter.restore();continue;
        }
        if(e.plan.kind==slideshow::TransitionKind::Fade){
            painter.save();painter.setOpacity(progress);painter.drawImage(region,layer.bitmap,sourceRect);painter.restore();continue;
        }
        if(e.plan.kind==slideshow::TransitionKind::Wipe){
            QRectF clip=region;
            if(e.plan.dx){clip.setWidth(region.width()*progress);if(e.plan.dx>0)clip.moveRight(region.right());}
            else{clip.setHeight(region.height()*progress);if(e.plan.dy>0)clip.moveBottom(region.bottom());}
            painter.save();painter.setClipRect(clip,Qt::IntersectClip);
            painter.drawImage(region,layer.bitmap,sourceRect);painter.restore();continue;
        }
        // Isolated bitmap preserves z-order; use the same verified masks as
        // the manual entrance renderer, with a transparent starting image.
        const auto source=layer.cropped?layer.bitmap:layer.bitmap.copy(layer.bounds);
        if(source.isNull())continue;
        QImage empty(source.size(),QImage::Format_ARGB32_Premultiplied);
        if(empty.isNull()){
            // Preserve the target on allocation failure instead of passing an
            // invalid frame into the transition compositor.
            painter.drawImage(region,source);continue;
        }
        empty.fill(Qt::transparent);
        slideshow::paintTransition(painter,region,empty,source,e.plan,progress);
    }
    painter.restore();
}
void SlideShow::paintObjectMotion(QPainter& painter,const QRectF& slide,qreal progress){
    painter.save();painter.setClipRect(slide,Qt::IntersectClip);painter.fillRect(slide,Qt::white);
    for(const auto& layer:m_motionLayers){
        if(layer.firstStep<0||layer.firstStep>m_entranceStep||layer.bitmap.isNull())continue;
        if(layer.firstStep==m_entranceStep)
            slideshow::paintMotionLayer(painter,slide,layer.bitmap,layer.bounds,m_transitionPlan,progress);
        else painter.drawImage(slide,layer.bitmap);
    }
    painter.restore();
}
void SlideShow::toggleHelp(){
    m_help=!m_help;m_digits.clear();
    if(m_help){m_advance.stop();m_inking=false;m_laserPoint=QPointF(-1,-1);unsetCursor();}
    else {if(m_inkMode)setCursor(Qt::CrossCursor);else if(m_laserMode||isFullScreen())setCursor(Qt::BlankCursor);}
    syncEffectHold();if(!m_help)restartAdvance();update();
}
void SlideShow::chooseSlide(){
    const auto indices=slideshow::visibleSlideIndices(m_visible);
    if(indices.isEmpty())return;
    QStringList choices;
    for(int i:indices)choices<<tr("Slide %1").arg(i+1);
    m_advance.stop();m_digits.clear();m_inking=false;m_pickerOpen=true;syncEffectHold();
    QPointer<SlideShow> safe(this);bool ok=false;
    const auto chosen=QInputDialog::getItem(this,tr("Đi đến slide"),tr("Chọn trang chiếu (không hiển thị slide đã ẩn):"),
        choices,qMax(0,int(indices.indexOf(m_part))),false,&ok);
    if(!safe)return;
    m_pickerOpen=false;syncEffectHold();
    const int row=choices.indexOf(chosen);
    if(ok&&row>=0&&row<indices.size()){
        m_blank=0;
        if(m_part!=indices[row]){m_part=indices[row];render();}
    }
    syncEffectHold();update();restartAdvance();setFocus(Qt::OtherFocusReason);
}
void SlideShow::paintHelp(QPainter& p){
    p.save();
    p.fillRect(rect(),QColor(15,23,42,225));
    p.setRenderHint(QPainter::Antialiasing);
    const qreal w=qMin(qreal(width()-16),qreal(620)),h=qMin(qreal(height()-16),qreal(428));
    if(w<=0||h<=0){p.restore();return;}
    const QRectF area((width()-w)/2,(height()-h)/2,w,h);
    p.setPen(Qt::NoPen);p.setBrush(QColor("#FFFFFF"));p.drawRoundedRect(area,12,12);
    const qreal scale=qMin(w/620.0,h/428.0);
    p.translate(area.center());p.scale(scale,scale);p.translate(-310,-214);
    QFont font=p.font();font.setPixelSize(24);font.setBold(true);p.setFont(font);
    p.setPen(QColor("#172554"));p.drawText(QRectF(24,12,572,38),Qt::AlignLeft|Qt::AlignVCenter,tr("Điều khiển trình chiếu"));
    font.setPixelSize(15);font.setBold(false);p.setFont(font);
    const QList<QPair<QString,QString>> controls{
        {tr("→ / Space"),tr("Hiệu ứng hoặc slide tiếp theo")},
        {tr("←"),tr("Quay lại")},
        {tr("G"),tr("Chọn slide trong danh sách · F2: menu")},
        {tr("Số + Enter"),tr("Đi nhanh đến slide theo số")},
        {tr("L"),tr("Bật / tắt bút laser")},
        {tr("I"),tr("Bút vẽ · U: hoàn tác · E: xóa nét")},
        {tr("B / W"),tr("Màn hình đen / trắng")},
        {tr("T / F3 / F4"),tr("Dừng tự chuyển / hiệu ứng / phát lại")},
        {tr("Home / End"),tr("Slide đầu / cuối")},
        {tr("Esc"),tr("Thoát trình chiếu")}
    };
    for(int k=0;k<controls.size();++k){
        const int y=56+k*29;
        if(k%2==0)p.fillRect(QRectF(20,y,580,30),QColor("#F1F5F9"));
        p.setPen(QColor("#0F766E"));p.drawText(QRectF(31,y,160,30),Qt::AlignVCenter|Qt::AlignLeft,controls[k].first);
        p.setPen(QColor("#334155"));p.drawText(QRectF(200,y,390,30),Qt::AlignVCenter|Qt::AlignLeft,controls[k].second);
    }
    p.setPen(QColor("#475569"));p.drawText(QRectF(24,365,572,43),Qt::AlignCenter,tr("F1, Esc hoặc nhấp chuột để quay lại trình chiếu"));
    p.restore();
}
QRectF SlideShow::slideBounds() const {
    if(m_img.isNull())return {};
    const QSizeF sz=QSizeF(m_img.size()).scaled(QSizeF(size()),Qt::KeepAspectRatio);
    return QRectF(QPointF((width()-sz.width())/2,(height()-sz.height())/2),sz);
}
void SlideShow::toggleInk(){
    m_inkMode=!m_inkMode;m_inking=false;m_digits.clear();
    if(m_inkMode){
        m_laserMode=false;m_laserPoint=QPointF(-1,-1);
        setMouseTracking(true);setCursor(Qt::CrossCursor);
    }else if(isFullScreen())setCursor(Qt::BlankCursor);
    else unsetCursor();
    syncEffectHold();restartAdvance();update();
}
void SlideShow::appendInk(const QPointF& position,bool start){
    const QRectF slide=slideBounds();
    if(m_blank||slide.isEmpty()||!slide.contains(position)){m_inking=false;return;}
    const QPointF point((position.x()-slide.left())/slide.width(),(position.y()-slide.top())/slide.height());
    // Keep memory and event cost bounded; ink is local to this slide and session.
    if(start){
        m_inking=m_ink.size()<128;
        if(m_inking){QPolygonF stroke;stroke.append(point);m_ink.append(std::move(stroke));}
    }else if(m_inking&&!m_ink.isEmpty()){
        auto& stroke=m_ink.last();
        if(stroke.size()<2048 && QLineF(stroke.last(),point).length()>=.001)stroke.append(point);
    }
    update();
}
void SlideShow::paintInk(QPainter& painter,const QRectF& slide){
    if(m_inkPart!=m_part||m_ink.isEmpty()||slide.isEmpty())return;
    painter.save();painter.setClipRect(slide,Qt::IntersectClip);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal thickness=qMax(qreal(2),slide.width()*.004);
    auto screenPoint=[&](const QPointF& point){return slide.topLeft()+QPointF(point.x()*slide.width(),point.y()*slide.height());};
    for(const auto& stroke:m_ink){
        if(stroke.isEmpty())continue;
        QPolygonF pixels;pixels.reserve(stroke.size());
        for(const auto& point:stroke)pixels.append(screenPoint(point));
        // Contrast outline keeps red ink visible on both dark and light slides.
        for(int pass=0;pass<2;++pass){
            const QColor color=pass==0?Qt::white:QColor("#DC2626");
            const qreal width=thickness+(pass==0?2:0);
            painter.setPen(QPen(color,width,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
            if(pixels.size()==1)painter.drawPoint(pixels.first());else painter.drawPolyline(pixels);
        }
    }
    painter.restore();
}
void SlideShow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), m_blank == 2 ? Qt::white : Qt::black);
    if(m_help){paintHelp(p);return;}
    if (m_blank) return;
    if (m_part < 0) {
        p.setPen(Qt::white);
        p.drawText(rect(), Qt::AlignCenter, tr("Không có slide hiển thị. Esc để thoát."));
        return;
    }
    if (m_img.isNull()) {
        p.setPen(Qt::white);
        p.drawText(rect(), Qt::AlignCenter, tr("Không hiển thị được slide này. Dùng phím mũi tên hoặc Esc."));
        return;
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF slideRect=slideBounds();
    if(m_transitionTimer.isActive()){
        const qreal progress=qBound(qreal(0),qreal(effectElapsed())/qMax(1,m_transitionPlan.durationMs),qreal(1));
        if(m_morphPlayback){
            if(slideshow::paintMorph(p,slideRect,m_morphFrom,m_morphTo,m_morphPaintPlan,progress)){
                if(progress>0&&progress<1)++m_morphPaintedFrames;
            }else{
                m_morphPaintFailed=true;
                setProperty("nativeMorphFailure",tr("Không vẽ được khung Morph trung gian"));
                p.drawImage(slideRect,m_img);
            }
        }else if(m_automaticPlayback&&!m_automaticPlans.isEmpty()){
            paintAutomaticEntrance(p,slideRect,int(effectElapsed()));
        }else if(slideshow::isObjectMotion(m_transitionPlan)&&!m_motionLayers.isEmpty()){
            paintObjectMotion(p,slideRect,progress);
        }else if(!m_entranceTransitionBounds.isEmpty()){
            p.drawImage(slideRect,m_transitionFrom);
            const qreal sx=slideRect.width()/m_img.width(),sy=slideRect.height()/m_img.height();
            const auto bounds=m_entranceTransitionBounds;
            const QRectF region(slideRect.left()+bounds.x()*sx,slideRect.top()+bounds.y()*sy,
                                bounds.width()*sx,bounds.height()*sy);
            slideshow::paintTransition(p,region,m_entranceTransitionOld,m_entranceTransitionNew,m_transitionPlan,progress);
        }else slideshow::paintTransition(p,slideRect,m_transitionFrom,m_img,m_transitionPlan,progress);
    }else p.drawImage(slideRect, m_img);
    paintInk(p,slideRect);
    // Screen-only pointer: no engine calls, no document edits, no mark on letterbox.
    if(m_laserMode && slideRect.contains(m_laserPoint)){
        p.save();
        p.setClipRect(slideRect);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(Qt::white,1.5));
        p.setBrush(QColor(238,35,45));
        p.drawEllipse(m_laserPoint,6.0,6.0);
        p.restore();
    }
}

void SlideShow::resizeEvent(QResizeEvent*) {
    // QWidget emits resize during show()/showFullScreen() as well as every
    // drag pixel. Do not duplicate the first render or interrupt an effect.
    if(!m_readyToRender)return;
    update();
    if(!m_transitionTimer.isActive()&&!m_advance.isActive()&&m_entrancePart!=m_part)
        m_resizeRender.start();
}

void SlideShow::keyPressEvent(QKeyEvent* e) {
    if(e->key()==Qt::Key_F3&&!e->isAutoRepeat()&&!m_help){toggleEffectPause();e->accept();return;}
    if(e->key()==Qt::Key_F4&&!e->isAutoRepeat()&&!m_help){replaySlide();e->accept();return;}
    if(e->key()==Qt::Key_F2&&!e->isAutoRepeat()&&!m_help&&m_presenterControls){showPresenterControls(true);m_presenterControls->showMenu();e->accept();return;}
    if(m_help){
        if(!e->isAutoRepeat()&&(e->key()==Qt::Key_F1||e->key()==Qt::Key_Escape))toggleHelp();
        e->accept();return;
    }
    if(!(e->modifiers()&(Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier))){
        if(e->key()==Qt::Key_F1){if(!e->isAutoRepeat())toggleHelp();e->accept();return;}
        if(e->key()==Qt::Key_G){if(!e->isAutoRepeat())chooseSlide();e->accept();return;}
        if(e->key()==Qt::Key_I){if(!e->isAutoRepeat())toggleInk();e->accept();return;}
        if(e->key()==Qt::Key_U||e->key()==Qt::Key_E){
            m_inking=false;
            if(!m_ink.isEmpty()){
                if(e->key()==Qt::Key_E)m_ink.clear();else m_ink.removeLast();
                update();
            }
            e->accept();return;
        }
    }
    if (e->key()>=Qt::Key_0 && e->key()<=Qt::Key_9 &&
        !(e->modifiers() & (Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier))) {
        if (m_digits.size()<9) m_digits+=QChar(ushort('0'+e->key()-Qt::Key_0));
        m_advance.stop();
        syncEffectHold();
        e->accept();
        return;
    }
    if ((e->key()==Qt::Key_Return || e->key()==Qt::Key_Enter) && !m_digits.isEmpty()) {
        const int target=slideshow::jumpTo(m_visible,m_digits);
        m_digits.clear();
        if(target>=0){m_part=target;m_blank=0;render();update();}
        else QToolTip::showText(QCursor::pos(),tr("Slide không tồn tại hoặc đã ẩn."),this);
        syncEffectHold();
        restartAdvance();
        e->accept();
        return;
    }
    const bool wasEntering=!m_digits.isEmpty();
    m_digits.clear();
    if(wasEntering){syncEffectHold();restartAdvance();}
    if (e->key()==Qt::Key_T &&
        !(e->modifiers() & (Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier))) {
        if(!e->isAutoRepeat()){
            m_paused=!m_paused;
            restartAdvance();
            QToolTip::showText(QCursor::pos(),m_paused?tr("Đã tạm dừng tự chuyển"):tr("Đã tiếp tục tự chuyển"),this);
        }
        e->accept();return;
    }
    if (!(e->modifiers() & (Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier))) {
        if(e->key()==Qt::Key_L){
            if(!e->isAutoRepeat()){
                if(m_inkMode)toggleInk();
                m_laserMode=!m_laserMode;
                m_laserPoint=QPointF(-1,-1);
                setMouseTracking(true);
                if(m_laserMode||isFullScreen())setCursor(Qt::BlankCursor);
                else unsetCursor();
                update();
            }
            e->accept();return;
        }
        if(e->key()==Qt::Key_N || e->key()==Qt::Key_P){
            go(e->key()==Qt::Key_N?1:-1);e->accept();return;
        }
    }
    switch (e->key()) {
    case Qt::Key_Escape: m_advance.stop(); close(); break;
    case Qt::Key_Right: case Qt::Key_Down: case Qt::Key_PageDown: case Qt::Key_Space: case Qt::Key_Return: case Qt::Key_Enter: go(+1); break;
    case Qt::Key_Left: case Qt::Key_Up: case Qt::Key_PageUp: case Qt::Key_Backspace: go(-1); break;
    case Qt::Key_B: case Qt::Key_Period:
        m_blank = m_blank == 1 ? 0 : 1; syncEffectHold();update();restartAdvance();break;
    case Qt::Key_W: case Qt::Key_Comma:
        m_blank = m_blank == 2 ? 0 : 2; syncEffectHold();update();restartAdvance();break;
    case Qt::Key_Home: case Qt::Key_End: {
        m_blank = 0;
        const int step = e->key() == Qt::Key_Home ? 1 : -1;
        int p = step > 0 ? 0 : m_count - 1;
        while (p >= 0 && p < m_count && !m_visible[p]) p += step;
        if (p >= 0 && p < m_count) { m_part = p; render(); }
        update(); restartAdvance(); break;
    }
    default: QWidget::keyPressEvent(e);
    }
}

void SlideShow::mousePressEvent(QMouseEvent* e) {
    if(m_help){toggleHelp();e->accept();return;}
    const bool wasEntering=!m_digits.isEmpty();
    m_digits.clear();
    // Mouse cancellation must release the same effect hold as keyboard
    // cancellation, including laser and annotation clicks that never call go().
    if(wasEntering){syncEffectHold();restartAdvance();}
    if(m_inkMode&&!m_blank){
        if(e->button()==Qt::LeftButton)appendInk(e->position(),true);
        else if(e->button()==Qt::RightButton){m_inking=false;if(!m_ink.isEmpty())m_ink.removeLast();update();}
        e->accept();return;
    }
    if (e->button() == Qt::RightButton) go(-1);
    else if (e->button() == Qt::LeftButton && m_laserMode && !m_blank) {
        m_laserPoint=e->position();update();restartAdvance();e->accept();
    }
    else if (e->button() == Qt::LeftButton) go(+1);
    else { restartAdvance(); QWidget::mousePressEvent(e); }
}

void SlideShow::mouseMoveEvent(QMouseEvent* e) {
    if(!m_inking&&e->buttons()==Qt::NoButton&&e->position().x()<190&&e->position().y()>height()-65)
        showPresenterControls(true);
    if(m_inkMode){if(m_inking&&(e->buttons()&Qt::LeftButton))appendInk(e->position(),false);e->accept();return;}
    if(m_laserMode){m_laserPoint=e->position();update();e->accept();return;}
    QWidget::mouseMoveEvent(e);
}

void SlideShow::mouseReleaseEvent(QMouseEvent* e){
    if(m_inkMode){if(m_inking&&e->button()==Qt::LeftButton)appendInk(e->position(),false);m_inking=false;e->accept();return;}
    QWidget::mouseReleaseEvent(e);
}
void SlideShow::leaveEvent(QEvent* e) {
    m_inking=false;
    if(m_laserMode){m_laserPoint=QPointF(-1,-1);update();}
    QWidget::leaveEvent(e);
}
