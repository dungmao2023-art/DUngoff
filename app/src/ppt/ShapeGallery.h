// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QCoreApplication>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QPolygonF>
#include <QString>
namespace pptshape {
// Shared native drawing tools: the same command and thumbnail in every gallery.
struct Choice {const char* command;const char* label;};
inline constexpr Choice choices[]{
    {".uno:BasicShapes.rectangle",QT_TRANSLATE_NOOP("PptShapeGallery","Chữ nhật")},
    {".uno:BasicShapes.round-rectangle",QT_TRANSLATE_NOOP("PptShapeGallery","Bo góc")},
    {".uno:BasicShapes.ellipse",QT_TRANSLATE_NOOP("PptShapeGallery","Elip")},
    {".uno:BasicShapes.isosceles-triangle",QT_TRANSLATE_NOOP("PptShapeGallery","Tam giác")},
    {".uno:BasicShapes.diamond",QT_TRANSLATE_NOOP("PptShapeGallery","Hình thoi")},
    {".uno:ArrowShapes.right-arrow",QT_TRANSLATE_NOOP("PptShapeGallery","Mũi tên")},
    {".uno:StarShapes.star5",QT_TRANSLATE_NOOP("PptShapeGallery","Ngôi sao")}
};
inline constexpr int count=sizeof(choices)/sizeof(choices[0]);
inline QString label(int k){return QCoreApplication::translate("PptShapeGallery",choices[k].label);}
inline QIcon icon(int k){
    if(k<0||k>=count)return {};
    QPixmap preview(64,44);preview.fill(Qt::transparent);
    QPainter painter(&preview);painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#A94728"),1.5));painter.setBrush(QColor("#F3C5B3"));
    const QRectF bounds(9,7,46,30);
    if(k==0)painter.drawRect(bounds);
    else if(k==1)painter.drawRoundedRect(bounds,7,7);
    else if(k==2)painter.drawEllipse(bounds);
    else {
        QPolygonF poly;
        if(k==3)poly<<QPointF(32,5)<<QPointF(55,37)<<QPointF(9,37);
        else if(k==4)poly<<QPointF(32,4)<<QPointF(58,22)<<QPointF(32,40)<<QPointF(6,22);
        else if(k==5)poly<<QPointF(7,14)<<QPointF(36,14)<<QPointF(36,5)<<QPointF(59,22)<<QPointF(36,39)<<QPointF(36,30)<<QPointF(7,30);
        else poly<<QPointF(32,3)<<QPointF(39,15)<<QPointF(54,16)<<QPointF(43,26)<<QPointF(46,40)<<QPointF(32,33)<<QPointF(18,40)<<QPointF(21,26)<<QPointF(10,16)<<QPointF(25,15);
        painter.drawPolygon(poly);
    }
    painter.end();return QIcon(preview);
}
}
