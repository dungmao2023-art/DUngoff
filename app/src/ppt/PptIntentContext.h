// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QString>
#include <QStringList>

namespace pptintent {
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
