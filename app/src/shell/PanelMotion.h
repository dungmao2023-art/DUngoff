// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QWidget>
#include <QLabel>
#include <QLayout>
#include <QPointer>
#include <QRegion>
#include <QVariantAnimation>
#include <QGuiApplication>
#include <QEasingCurve>
#include <functional>

namespace shell {
// Animate only clipping, never the document canvas geometry per frame.
// Offscreen acceptance tests and reduced-motion overrides remain deterministic.
inline bool panelMotionEnabled(const QWidget* panel){
    return panel&&panel->parentWidget()&&panel->parentWidget()->isVisible()&&
        QGuiApplication::platformName()!=QStringLiteral("offscreen")&&
        QGuiApplication::platformName()!=QStringLiteral("minimal")&&
        !qEnvironmentVariableIsSet("DUNG_DISABLE_PANEL_MOTION");
}
inline void revealPanel(QWidget* panel,bool open,bool left,const std::function<void()>& apply){
    if(!panel)return;
    if(auto* previous=panel->findChild<QVariantAnimation*>(QStringLiteral("PanelRevealMotion"),Qt::FindDirectChildrenOnly)){
        previous->stop();delete previous;
    }
    panel->clearMask();
    const bool animate=panelMotionEnabled(panel)&&panel->isHidden()==open;
    QPointer<QLabel> ghost;
    if(animate&&!open&&!panel->size().isEmpty()){
        auto* host=panel->window();
        // Keep the closing snapshot inside its document, so switching tabs
        // hides it immediately instead of painting over the next document.
        for(auto* ancestor=panel->parentWidget();ancestor;ancestor=ancestor->parentWidget()){
            if(ancestor->inherits("DocumentTab")||ancestor->inherits("PdfToolsDialog")){host=ancestor;break;}
        }
        const auto snapshot=panel->grab();
        if(!snapshot.isNull()){
            ghost=new QLabel(host);
            ghost->setAttribute(Qt::WA_TransparentForMouseEvents);
            ghost->setPixmap(snapshot);
            ghost->setGeometry(QRect(panel->mapTo(host,QPoint()),panel->size()));
        }
    }
    apply();
    if(!animate){if(ghost)delete ghost.data();return;}
    if(auto* parent=panel->parentWidget())if(parent->layout())parent->layout()->activate();
    QWidget* target=open?panel:ghost.data();
    if(!target||target->size().isEmpty()){if(ghost)delete ghost.data();return;}
    if(ghost){ghost->show();ghost->raise();}
    auto* animation=new QVariantAnimation(panel);
    animation->setObjectName(QStringLiteral("PanelRevealMotion"));
    animation->setDuration(220);
    animation->setEasingCurve(QEasingCurve::OutCubic);
    animation->setStartValue(open?0.0:1.0);
    animation->setEndValue(open?1.0:0.0);
    QPointer<QWidget> surface(target);
    auto frame=[surface,left](qreal fraction){
        if(!surface)return;
        const int width=qMax(1,qRound(surface->width()*fraction));
        surface->setMask(QRegion(left?0:surface->width()-width,0,width,surface->height()));
    };
    frame(open?0.0:1.0);
    QObject::connect(animation,&QVariantAnimation::valueChanged,panel,[frame](const QVariant& value){frame(value.toReal());});
    QObject::connect(animation,&QVariantAnimation::finished,panel,[surface,ghost,animation]{
        if(surface&&!ghost)surface->clearMask();
        if(ghost)ghost->hide();
        animation->deleteLater();
    });
    if(ghost)QObject::connect(animation,&QObject::destroyed,ghost,[ghost]{if(ghost)delete ghost.data();});
    animation->start();
}
} // namespace shell
