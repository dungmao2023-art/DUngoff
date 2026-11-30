#pragma once
#include "dung/Engine.h"
#include <QImage>
#include <QWidget>
#include <QVector>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QPointF>
#include <QPolygonF>
#include <QElapsedTimer>
#include <QCache>
#include <QJsonObject>
#include "SlideTransitionPlayback.h"
#include "SimpleEntrance.h"
#include "MorphRenderer.h"
#include "PptxAutomaticPlayback.h"
#include "../tools/filetools/ZipLite.h"

class QScreen;
class QToolButton;
class QMenu;

// Trình chiếu toàn màn hình trong cửa sổ Qt: vẽ từng trang bằng paintPartTile,
// không đổi trang hiện tại của tài liệu và không mở cửa sổ LibreOffice.
class SlideShow : public QWidget {
    Q_OBJECT
public:
    SlideShow(dung::Document* doc, int startPart, QWidget* parent = nullptr, bool fullscreen = true, QScreen* targetScreen = nullptr, int intervalMs = 0, slideshow::SignatureStyle signature = slideshow::SignatureStyle::Native);

    // Inspector preview: show the incoming transition directly from the
    // completed preceding slide, without making the user step through it.
    bool previewIncomingTransition(int destination);

protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
    void resizeEvent(QResizeEvent*) override;

private:
    bool hidden(int part);
    void go(int delta);
    void render();
    void restartAdvance();
    bool hasPendingEffects() const;
    int advanceDelay() const;
    bool prepareEntrance();
    bool preparePptxEntrance();
    void paintPptxEntrance(QPainter& painter,const QRectF& slide,int elapsedMs);
    slideshow::MorphScene m_pptxEntranceScene;
    QHash<unsigned,slideshow::PptxEntrance> m_pptxEntrancePlans;
    QVector<QVector<slideshow::PptxEntrance>> m_nativeEntrances;
    void resetEntrance();
    void stopTransition();
    void startTransition(const QImage& previous,int previousPart);
    bool prepareMorph(int previousPart,const QImage& previous);
    bool morphScene(int part,bool initial,slideshow::MorphScene* scene,QString* error);
    QVector<int> m_nativeMorphMs;
    QString m_morphSource;
    QStringList m_morphEntries;
    ft::ZipReader m_nativePackage; // immutable package index for this show
    QVector<QVector<slideshow::MorphObject>> m_morphObjects;
    QHash<QString,QString> m_morphMediaDigest;
    QHash<QString,slideshow::MorphMediaPreview> m_morphMediaPreviews;
    QHash<QString,QString> m_morphSceneFailures;
    QHash<int,QJsonObject> m_slideMetadata;
    QSize m_layerSize;
    bool m_heavyDeck=false;
    int m_sceneLoads=0,m_sceneFailureHits=0;
    slideshow::MorphScene m_morphFrom,m_morphTo,m_morphCache;
    slideshow::MorphPaintPlan m_morphPaintPlan;
    QSizeF m_nativePageEmu;
    int m_morphCachePart=-1;
    // Additional bounded LRU for revisiting slides. QImage data is shared
    // with the currently displayed scene until it is no longer needed.
    QCache<QString,slideshow::MorphScene> m_morphReplayCache{48*1024}; // KiB
    int m_morphReplayHits=0;
    bool m_morphPlayback=false;
    int m_morphPaintedFrames=0;
    bool m_morphPaintFailed=false;
    void chooseSlide();
    void buildPresenterControls();
    void showPresenterControls(bool visible);
    void tracePlayback(const QString& event,const QString& detail={});
    QToolButton* m_presenterControls=nullptr;
    QMenu* m_presenterMenu=nullptr;
    QTimer m_controlsHide;
    QString m_playbackLog;
    void toggleHelp();
    void paintHelp(QPainter& painter);
    QRectF slideBounds() const;
    void paintInk(QPainter& painter,const QRectF& slide);
    void toggleInk();
    void appendInk(const QPointF& position,bool start);
    QImage m_transitionFrom;
    QTimer m_transitionTimer;
    QElapsedTimer m_transitionClock;
    qint64 m_effectPauseAt=-1,m_effectPausedTotal=0;
    qint64 effectElapsed() const;
    void startEffectClock();
    void toggleEffectPause();
    void syncEffectHold();
    void replaySlide();
    bool m_effectUserPaused=false,m_menuOpen=false,m_pickerOpen=false;
    slideshow::TransitionPlan m_transitionPlan;
    QRect m_entranceTransitionBounds;
    QImage m_entranceTransitionOld,m_entranceTransitionNew;
    QVector<slideshow::TransitionPlan> m_entrancePlans;
    QVector<slideshow::AutomaticEntrance> m_automaticPlans;
    bool m_automaticPlayback=false;
    void paintAutomaticEntrance(QPainter& painter,const QRectF& slide,int elapsedMs);
    struct MotionLayer {QImage bitmap;int firstStep;QRect bounds;bool cropped=false;};
    QSize m_motionCanvasSize;
    QVector<MotionLayer> m_motionLayers;
    void paintObjectMotion(QPainter& painter,const QRectF& slide,qreal progress);
    slideshow::SignatureStyle m_signature=slideshow::SignatureStyle::Native;

    dung::Document* m_doc;
    int m_part;
    int m_count;
    QVector<bool> m_visible;
    QVector<int> m_nativeAdvanceMs;
    void readNativeTiming();
    QString m_digits;
    int m_blank = 0; // 0: slide, 1: black, 2: white
    long m_w = 0, m_h = 0; // twip
    QImage m_img;
    // The modal slideshow holds a stable document. Bound cached static
    // bitmaps separately from the verified Morph sprite cache (cost in KiB).
    QCache<QString,QImage> m_staticFrameCache{24*1024};
    int m_staticFrameHits=0;
    QVector<QImage> m_entranceFrames;
    int m_entranceStep=0;
    int m_entrancePart=-1;
    QTimer m_advance;
    QTimer m_resizeRender;
    bool m_readyToRender=false;
    int m_intervalMs = 0;
    bool m_paused = false;
    bool m_laserMode = false;
    bool m_help = false;
    bool m_inkMode = false, m_inking = false;
    int m_inkPart = -1;
    QVector<QPolygonF> m_ink;
    QPointF m_laserPoint{-1,-1};
};
