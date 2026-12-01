// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "NativeWorkbook.h"
#include <QRegularExpression>
#include <cmath>
namespace dung::excel {
// Limited lossless edit primitive: replace the text of an existing plain
// numeric or inline-string cell. Never rewrite the sheet, its namespaces,
// styles, relationships, formulas, rich text, or extension elements.
// Formula-free save is deliberately narrow until dependency recalculation
// is connected. Reject sheets with dependent or unsupported structures.
inline bool plainWorksheetForSave(const QByteArray& xml,QString* error=nullptr){
    QXmlStreamReader r(xml);int depth=0;bool root=false;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return ooxml::fail(error,"DTD is unsupported");
        if(r.isStartElement()){
            ++depth;const auto n=r.name();const bool own=r.namespaceUri()==spreadsheetNs;
            if(depth==1){root=own&&n==QLatin1String("worksheet");if(!root)return ooxml::fail(error,"Invalid worksheet");}
            if(own&&(n==QLatin1String("f")||n==QLatin1String("sheetProtection")||
                n==QLatin1String("mergeCells")||n==QLatin1String("tableParts")||
                n==QLatin1String("dataValidations")||n==QLatin1String("conditionalFormatting")||
                n==QLatin1String("extLst")))
                return ooxml::fail(error,"Workbook contains formulas or dependent structures; use the full editor");
        }else if(r.isEndElement())--depth;
    }
    return root&&!r.hasError() ? true : ooxml::fail(error,"Invalid worksheet XML");
}
inline bool patchPlainCell(const QByteArray& xml,int row,int col,const QString& replacement,
                           QByteArray* out,QString* error=nullptr){
    if(!out||row<0||row>=maxRows||col<0||col>=maxColumns||replacement.size()>32767)
        return ooxml::fail(error,"Invalid cell edit");
    const QString source=QString::fromUtf8(xml);
    if(source.toUtf8()!=xml||source.contains(QChar(0)))return ooxml::fail(error,"Only UTF-8 worksheet XML is supported");
    QXmlStreamReader r(source);int depth=0;
    bool root=false,inData=false,inRow=false,target=false,formula=false,unsupported=false;
    bool found=false;QString type;qsizetype begin=-1,end=-1;
    while(!r.atEnd()){
        r.readNext();
        if(r.isDTD())return ooxml::fail(error,"DTD is unsupported");
        if(r.isStartElement()){
            ++depth;
            const bool own=r.namespaceUri()==spreadsheetNs;
            const auto name=r.name();
            if(depth==1){root=own&&name==QLatin1String("worksheet");if(!root)return ooxml::fail(error,"Invalid worksheet");}
                if(depth==2&&own&&(name==QLatin1String("sheetProtection")||name==QLatin1String("mergeCells")||
                name==QLatin1String("tableParts")||name==QLatin1String("dataValidations")))
                return ooxml::fail(error,"Worksheet contains protected or dependent structures");
            if(depth==2&&own&&name==QLatin1String("sheetData"))inData=true;
            if(inData&&depth==3&&own&&name==QLatin1String("row"))inRow=true;
            if(inRow&&depth==4&&own&&name==QLatin1String("c")){
                int rr=0,cc=0;
                if(parseAddress(r.attributes().value("r").toString(),&rr,&cc)&&rr==row&&cc==col){
                    if(found)return ooxml::fail(error,"Duplicate target cell");
                    found=target=true;type=r.attributes().value("t").toString();
                    // Metadata may carry dynamic arrays or rich-data semantics.
                    if(r.attributes().hasAttribute("cm")||r.attributes().hasAttribute("vm"))unsupported=true;
                }
            }else if(target){
                if(own&&name==QLatin1String("f"))formula=true;
                const bool plainNumber=depth==5&&own&&name==QLatin1String("v")&&(type.isEmpty()||type=="n");
                const bool plainString=depth==6&&own&&name==QLatin1String("t")&&type=="inlineStr";
                if(plainNumber||plainString){
                    if(begin>=0)return ooxml::fail(error,"Multiple cell values");
                    const auto start=r.characterOffset();
                    const auto value=r.readElementText(QXmlStreamReader::ErrorOnUnexpectedElement);
                    const auto finish=r.characterOffset();
                    --depth;
                    if(start<0||finish<=start||finish>source.size()||r.hasError())
                        return ooxml::fail(error,"Unsupported cell value markup");
                    const auto closing=source.lastIndexOf('<',finish-1);
                    if(closing<start||source.mid(closing,2)!="</"||
                       source.mid(start,closing-start).contains('<'))
                        return ooxml::fail(error,"Cell value boundary cannot be verified");
                    // Verify the exact XML text slice independently before changing it.
                    QXmlStreamReader verify(QStringLiteral("<v>")+source.mid(start,closing-start)+QStringLiteral("</v>"));
                    if(!verify.readNextStartElement()||verify.readElementText()!=value||verify.hasError())
                        return ooxml::fail(error,"Cell value boundary cannot be verified");
                    begin=start;end=closing;
                }else if(!(own&&depth==5&&name==QLatin1String("is")&&type=="inlineStr"))unsupported=true;
            }
        }else if(r.isEndElement()){
            if(depth==4)target=false;
            if(depth==3)inRow=false;
            if(depth==2)inData=false;
            --depth;
        }
    }
    if(r.hasError()||!root||!found||formula||unsupported||begin<0||end<begin)
        return ooxml::fail(error,"Only existing plain numeric or inline text cells can be changed");
    QString encoded=replacement;
    if(type.isEmpty()||type=="n"){
        static const QRegularExpression numeric(QStringLiteral(R"(\A[+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?\z)"));
        bool ok=false;const double n=replacement.toDouble(&ok);
        if(!numeric.match(replacement).hasMatch()||!ok||!std::isfinite(n))
            return ooxml::fail(error,"Enter a finite number");
    }else{
        // Avoid OOXML escape sequences, XML-invalid controls and whitespace
        // requiring a change to xml:space (the rest of the XML stays intact).
        static const QRegularExpression escapeCode(QStringLiteral(R"(_x[0-9A-Fa-f]{4}_)"));
        if(replacement!=replacement.trimmed()||escapeCode.match(replacement).hasMatch())
            return ooxml::fail(error,"Unsupported whitespace or OOXML escape in text");
        for(auto ch:replacement)if(ch.unicode()<32||ch.unicode()==0xfffe||ch.unicode()==0xffff)
            return ooxml::fail(error,"Unsupported text character");
        encoded.replace("&","&amp;");encoded.replace("<","&lt;");encoded.replace(">","&gt;");
    }
    QString edited=source;edited.replace(begin,end-begin,encoded);
    QXmlStreamReader verify(edited);
    while(!verify.atEnd())verify.readNext();
    if(verify.hasError())return ooxml::fail(error,"Edited XML is invalid");
    *out=edited.toUtf8();if(error)error->clear();return true;
}
}
