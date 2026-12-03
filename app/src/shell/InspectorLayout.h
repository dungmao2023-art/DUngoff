// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QGridLayout>
#include <QPushButton>
#include <QSizePolicy>

namespace sidebar {
// Keep long commands readable: use both columns if the preferred button
// width cannot fit a single cell. Never truncate the action's label.
struct InspectorSlot {int row;int column;int span;};
inline InspectorSlot inspectorSlot(int& cursor,int preferredWidth,int availableWidth,int gap=5){
    const bool wide=preferredWidth>(qMax(0,availableWidth-gap)/2);
    if(wide&&cursor%2)++cursor;
    const InspectorSlot slot{cursor/2,cursor%2,wide?2:1};
    cursor+=slot.span;
    return slot;
}
inline void placeInspectorButton(QGridLayout* grid,QPushButton* button,int& cursor,int availableWidth){
    button->ensurePolished();
    const auto slot=inspectorSlot(cursor,button->sizeHint().width(),availableWidth,grid->horizontalSpacing());
    grid->setColumnStretch(0,1);grid->setColumnStretch(1,1);
    button->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    if(button->toolTip().isEmpty())button->setToolTip(button->text());
    if(button->accessibleName().isEmpty())button->setAccessibleName(button->text());
    grid->addWidget(button,slot.row,slot.column,1,slot.span);
}
}
