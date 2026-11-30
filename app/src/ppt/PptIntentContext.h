// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QString>
#include <QStringList>
#include <QRegularExpression>
#include <QRect>

namespace pptintent {
// LOK graphic-selection coordinates are twips in the document, independent
// of canvas zoom. Never treat text cursor rectangles as object dimensions.
inline QRect graphicBounds(const QString& payload){
    static const QRegularExpression re(QStringLiteral("^\\s*(-?\\d+)\\s*,\\s*(-?\\d+)\\s*,\\s*([1-9]\\d*)\\s*,\\s*([1-9]\\d*)(?:\\s*,|\\s*$)"));
    const auto m=re.match(payload);
    if(!m.hasMatch())return {};
    bool xok=false,yok=false,wok=false,hok=false;
    const int x=m.captured(1).toInt(&xok),y=m.captured(2).toInt(&yok),
              w=m.captured(3).toInt(&wok),h=m.captured(4).toInt(&hok);
    if(!xok||!yok||!wok||!hok||qAbs(qint64(x))>1000000||qAbs(qint64(y))>1000000||w>1000000||h>1000000)return {};
    return QRect(x,y,w,h);
}
// Order useful tasks ahead of the full catalog, never infer a write target.
inline QStringList recommendedCommands(int group,bool nativeMorph=false) {
    if(nativeMorph){
        if(group==3)return {"ppt.nativeTextEdit","ppt.nativeInsertShape","ppt.nativeTextBatchEdit","ppt.nativeTextStyle"};
        if(group==4)return {"ppt.nativeInsertPicture","ppt.nativePictureReplace","ppt.nativeGeometryEdit","ppt.alignObjects"};
        if(group==5)return {"ppt.nativeGeometryEdit","ppt.nativeInsertShape","ppt.alignObjects","ppt.layerUp"};
        if(group==1)return {"animation","ppt.preview","ppt.compatibility"};
        if(group==2)return {"ppt.previewMorph","ppt.transitionEffect.11","ppt.morphPair","ppt.compatibility"};
        if(group==7)return {"ppt.duplicateNative","ppt.nativeInsertPicture","ppt.nativeInsertShape","category:2"};
    }
    switch(group) {
    case 1: return {"animation","ppt.animationEffect.1","ppt.animationEffect.10","ppt.animationPresetClick"};
    case 2: return {"ppt.transitionEffect.11","ppt.morphPair","ppt.transitionEffect.1","ppt.transitionNote"};
    case 3: return {"ppt.fontSize","ppt.textColor","category:1",".uno:DefaultBullet"};
    case 4: return {"ppt.resizeObject","ppt.alignObjects","category:1","ppt.rotateObject"};
    case 5: return {"ppt.alignObjects","ppt.resizeObject","ppt.group","category:1"};
    case 6: return {"ppt.diagramCopy","ppt.diagramCopy.timeline","ppt.diagramCopy.mindmap","ppt.diagramCopy.cards"};
    case 7: return {"design","category:2",".uno:InsertPage",".uno:DuplicatePage"};
    case 8: return {"ppt.preview","ppt.showHere","ppt.showTimed","ppt.notes"};
    default: return {};
    }
}
// LibreOfficeKit CONTEXT_CHANGED supplies application ID + context,
// not a graphic bounding rectangle. Unknown contexts must not be guessed.
inline int categoryForContext(const QString& payload) {
    const auto parts=payload.simplified().split(QLatin1Char(' '));
    if(parts.size()!=2||parts.first()!=QLatin1String("com.sun.star.presentation.PresentationDocument"))
        return -1;
    const auto context=parts.last();
    if(context==QLatin1String("TextObject")||context==QLatin1String("DrawText")||
       context==QLatin1String("OutlineText")||context==QLatin1String("Text")||
       context==QLatin1String("DrawFontwork"))return 3;
    if(context==QLatin1String("Graphic"))return 4;
    if(context==QLatin1String("Draw")||context==QLatin1String("DrawLine")||
       context==QLatin1String("3DObject")||context==QLatin1String("MultiObject"))return 5;
    if(context==QLatin1String("Table"))return 9;
    if(context==QLatin1String("DrawPage")||context==QLatin1String("SlidesorterPage")||
       context==QLatin1String("empty")||context==QLatin1String("default"))return 7;
    return -1;
}
}
