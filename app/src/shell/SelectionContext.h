// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QString>
#include <QStringList>
#include <QRect>

namespace sidebar {
enum class WordSelection { General, Text, Image, Table };
enum class ExcelSelection { Cell, Range, Chart, Object };

inline WordSelection wordSelection(const QString& payload) {
    const auto parts=payload.simplified().split(QLatin1Char(' '));
    if(parts.size()!=2||parts.first()!=QLatin1String("com.sun.star.text.TextDocument"))
        return WordSelection::General;
    const auto type=parts.last();
    if(type==QLatin1String("Graphic"))return WordSelection::Image;
    if(type==QLatin1String("Table"))return WordSelection::Table;
    if(type==QLatin1String("Text"))return WordSelection::Text;
    return WordSelection::General;
}
inline ExcelSelection excelSelection(const QString& payload,const QRect& graphic,
                                      const QRect& cell,const QRect& range) {
    const auto parts=payload.simplified().split(QLatin1Char(' '));
    if(parts.size()==2&&(parts.first()==QLatin1String("com.sun.star.chart2.ChartDocument")||
        (parts.first()==QLatin1String("com.sun.star.sheet.SpreadsheetDocument")&&parts.last()==QLatin1String("Chart"))))
        return ExcelSelection::Chart;
    if(graphic.isValid())return ExcelSelection::Object;
    if(cell.isValid()&&range.isValid()&&(range.width()>cell.width()+2||range.height()>cell.height()+2))
        return ExcelSelection::Range;
    return ExcelSelection::Cell;
}
// Display an exclusive engine-confirmed choice only. Unknown/mixed or
// contradictory states must not be presented as a definite format.
inline int confirmedChoice(const QStringList& states) {
    int selected=-1;
    for(int i=0;i<states.size();++i)if(states[i]==QLatin1String("true")){
        if(selected>=0)return -1;
        selected=i;
    }
    return selected;
}
// A suggestion is never permission to edit an obsolete selection.
inline bool currentSelection(qulonglong displayed,qulonglong actual,const QString& displayedContext,
                             const QString& actualContext) {
    return displayed==actual&&displayedContext==actualContext;
}
}
