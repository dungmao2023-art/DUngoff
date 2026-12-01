// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "NativeGrid.h"
#include <QStyledItemDelegate>
#include <QPainter>
#include <QStyle>
namespace dung::excel {
class NativeGridDelegate final:public QStyledItemDelegate {
public:
    explicit NativeGridDelegate(NativeGridModel* model,QObject* parent=nullptr)
        :QStyledItemDelegate(parent),m_model(model){}
    void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index)const override{
        QStyleOptionViewItem adjusted(option);
        if(m_model&&m_model->wraps(index)){
            adjusted.features|=QStyleOptionViewItem::WrapText;
            adjusted.textElideMode=Qt::ElideNone;
        }else adjusted.features&=~QStyleOptionViewItem::WrapText;
        QStyledItemDelegate::paint(painter,adjusted,index);
        const auto* border=m_model?m_model->borderStyle(index):nullptr;
        if(!border)return;
        painter->save();painter->setClipRect(option.rect,Qt::IntersectClip);
        const auto r=option.rect.adjusted(0,0,-1,-1);
        auto draw=[&](const NativeBorderSide& side,QPoint a,QPoint b,QPoint inset){
            if(side.style.isEmpty()||side.style=="none")return;
            const QColor color=side.rgb.isEmpty()?option.palette.color(QPalette::Text):QColor(side.rgb);
            QPen pen(color.isValid()?color:option.palette.color(QPalette::Text));
            if(side.style=="thick")pen.setWidth(3);
            else if(side.style.startsWith("medium"))pen.setWidth(2);
            else pen.setWidth(1);
            if(side.style=="dotted"||side.style=="hair")pen.setStyle(Qt::DotLine);
            else if(side.style.contains("DashDotDot",Qt::CaseInsensitive))pen.setStyle(Qt::DashDotDotLine);
            else if(side.style.contains("DashDot",Qt::CaseInsensitive))pen.setStyle(Qt::DashDotLine);
            else if(side.style.contains("dash",Qt::CaseInsensitive))pen.setStyle(Qt::DashLine);
            painter->setPen(pen);painter->drawLine(a,b);
            if(side.style=="double")painter->drawLine(a+inset,b+inset);
        };
        draw(border->left,r.topLeft(),r.bottomLeft(),QPoint(2,0));
        draw(border->right,r.topRight(),r.bottomRight(),QPoint(-2,0));
        draw(border->top,r.topLeft(),r.topRight(),QPoint(0,2));
        draw(border->bottom,r.bottomLeft(),r.bottomRight(),QPoint(0,-2));
        painter->restore();
    }
private:
    NativeGridModel* m_model=nullptr;
};
}
