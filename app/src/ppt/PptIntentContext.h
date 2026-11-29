// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QString>
#include <QStringList>

namespace pptintent {
// Order useful tasks ahead of the full catalog, never infer a write target.
inline QStringList recommendedCommands(int group) {
    switch(group) {
    case 1: return {"animation","ppt.animationEffect.1","ppt.animationEffect.10","ppt.animationPresetClick"};
    case 2: return {"ppt.transitionEffect.1","ppt.transitionEffect.2","ppt.transitionEffect.3","ppt.transitionNote"};
    case 3: return {"ppt.fontSize","ppt.textColor","category:1",".uno:DefaultBullet"};
    case 4: return {"ppt.resizeObject","ppt.alignObjects","category:1","ppt.rotateObject"};
    case 5: return {"ppt.alignObjects","ppt.resizeObject","ppt.group","category:1"};
    case 6: return {"ppt.diagramCopy","ppt.diagramCopy.timeline","ppt.diagramCopy.mindmap","ppt.diagramCopy.cards"};
    case 7: return {"design","ppt.diagramCopy.agenda","ppt.diagramCopy.compare","category:2"};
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
