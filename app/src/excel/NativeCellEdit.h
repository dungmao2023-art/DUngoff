// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "NativeWorkbook.h"
#include <QRegularExpression>
#include <cmath>
#include <algorithm>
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

// Classify explicit scalar input, without treating formula-looking text as
// a formula. Leading zero identifiers remain text.
inline bool scalarInput(const QString& value,QString* type,QString* error=nullptr){
    if(!type||value.size()>32767||value.startsWith('='))
        return ooxml::fail(error,"Formula input requires the full editor");
    static const QRegularExpression escaped(QStringLiteral(R"(_x[0-9a-fA-F]{4}_)"));
    if(escaped.match(value).hasMatch())return ooxml::fail(error,"Unsupported OOXML escape");
    for(auto ch:value)if(ch.unicode()<32||ch.unicode()==0xfffe||ch.unicode()==0xffff)
        return ooxml::fail(error,"Unsupported text character");
    static const QRegularExpression number(QStringLiteral(R"(\A[+-]?(?:0|[1-9][0-9]*)(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?\z)"));
    bool ok=false;const double n=value.toDouble(&ok);
    *type=number.match(value).hasMatch()&&ok&&std::isfinite(n)?QStringLiteral("n"):QStringLiteral("inlineStr");
    return true;
}
inline QString scalarXml(QString prefix,QString address,QString style,const QString& type,QString value){
    value.replace("&","&amp;");value.replace("<","&lt;");value.replace(">","&gt;");
    const auto c=prefix+"c",v=prefix+"v",is=prefix+"is",t=prefix+"t";
    const auto attributes=QStringLiteral(" r=\"")+address+"\""+(style.isEmpty()?QString():QStringLiteral(" s=\"")+style+"\"");
    if(type=="n")return "<"+c+attributes+"><"+v+">"+value+"</"+v+"></"+c+">";
    return "<"+c+attributes+" t=\"inlineStr\"><"+is+"><"+t+" xml:space=\"preserve\">"+value+"</"+t+"></"+is+"></"+c+">";
}
// Internal cell patch after sparse rows and dimensions have been prepared.
inline bool patchScalarCellWithinRange(const QByteArray& xml,int row,int col,const QString& value,
                            QByteArray* out,QString* error=nullptr){
    QString type;
    if(!out||row<0||row>=maxRows||col<0||col>=maxColumns||!scalarInput(value,&type,error))return false;
    if(!plainWorksheetForSave(xml,error))return false;
    const QString source=QString::fromUtf8(xml);
    if(source.toUtf8()!=xml||source.contains(QChar(0)))return ooxml::fail(error,"Only UTF-8 worksheet XML is supported");
    QXmlStreamReader r(source);int depth=0,activeRow=-1,lastCol=-1;
    bool inData=false,foundRow=false,target=false,found=false,allowed=true,dimensionOk=true;
    qsizetype begin=-1,end=-1,insert=-1;
    QString prefix,style,address;
    int n=col+1;while(n>0){address.prepend(QChar(ushort('A'+(n-1)%26)));n=(n-1)/26;}address+=QString::number(row+1);
    while(!r.atEnd()){
        r.readNext();
        if(r.isDTD())return ooxml::fail(error,"DTD is unsupported");
        if(r.isStartElement()){
            ++depth;const bool own=r.namespaceUri()==spreadsheetNs;const auto name=r.name();
            const auto offset=r.characterOffset();
            if(depth==2&&own&&name==QLatin1String("dimension")){
                const auto bounds=r.attributes().value("ref").toString().split(':');
                int r1=0,c1=0,r2=0,c2=0;
                dimensionOk=(bounds.size()==1||bounds.size()==2)&&parseAddress(bounds.first(),&r1,&c1)&&
                    parseAddress(bounds.last(),&r2,&c2)&&row>=r1&&row<=r2&&col>=c1&&col<=c2;
            }
            if(depth==2&&own&&name==QLatin1String("sheetData"))inData=true;
            if(inData&&depth==3&&own&&name==QLatin1String("row")){
                bool ok=false;activeRow=r.attributes().value("r").toInt(&ok)-1;
                if(!ok||activeRow<0||activeRow>=maxRows)return ooxml::fail(error,"Invalid row");
                if(activeRow==row){
                    if(foundRow)return ooxml::fail(error,"Duplicate row");
                    foundRow=true;lastCol=-1;
                    prefix=r.prefix().isEmpty()?QString():r.prefix().toString()+":";
                    // Self-closing rows and row spans are not rewritten.
                    const auto spans=r.attributes().value("spans").toString();
                    if(!spans.isEmpty()){
                        const auto b=spans.split(':');bool aok=false,bok=false;
                        const int a=b.value(0).toInt(&aok),z=b.value(1).toInt(&bok);
                        if(b.size()!=2||!aok||!bok||col+1<a||col+1>z)dimensionOk=false;
                    }
                }
            }
            if(activeRow==row&&depth==4){
                if(!own||name!=QLatin1String("c"))return ooxml::fail(error,"Unsupported row content");
                int rr=0,cc=0;
                if(!parseAddress(r.attributes().value("r").toString(),&rr,&cc)||rr!=row||cc<=lastCol)
                    return ooxml::fail(error,"Invalid cell order");
                lastCol=cc;
                const auto start=source.lastIndexOf('<',offset-1);
                if(start<0||source.mid(start,2)=="</")return ooxml::fail(error,"Cell boundary unavailable");
                if(cc>col&&insert<0)insert=start;
                if(cc==col){
                    found=target=true;begin=start;style=r.attributes().value("s").toString();
                    const auto old=r.attributes().value("t").toString();
                    if(!(old.isEmpty()||old=="n"||old=="inlineStr"))allowed=false;
                    for(const auto& attr:r.attributes()){
                        const auto key=attr.qualifiedName();
                        if(key!=QLatin1String("r")&&key!=QLatin1String("s")&&key!=QLatin1String("t"))allowed=false;
                    }
                    if(!style.isEmpty()){bool ok=false;const int s=style.toInt(&ok);if(!ok||s<0||QString::number(s)!=style)allowed=false;}
                }
            }else if(target){
                if(!own||!((depth==5&&(name==QLatin1String("v")||name==QLatin1String("is")))||
                    (depth==6&&name==QLatin1String("t"))))allowed=false;
            }
        }else if(r.isEndElement()){
            if(depth==4&&target){end=r.characterOffset();target=false;}
            if(depth==3&&activeRow==row){
                const auto finish=r.characterOffset();
                const auto close=source.lastIndexOf('<',finish-1);
                if(insert<0&&close>=0&&source.mid(close,2)=="</")insert=close;
            }
            if(depth==3)activeRow=-1;
            if(depth==2)inData=false;
            --depth;
        }
    }
    if(r.hasError()||!foundRow||!dimensionOk||!allowed||
       (found&&(begin<0||end<=begin||end>source.size()))||(!found&&insert<0))
        return ooxml::fail(error,"Cell requires the full editor or lies outside the existing used row/range");
    // The generated cell inherits the row namespace and retains its style.
    QString edited=source;
    const auto replacement=scalarXml(prefix,address,style,type,value);
    if(found)edited.replace(begin,end-begin,replacement);
    else edited.insert(insert,replacement);
    QXmlStreamReader verify(edited);
    while(!verify.atEnd())verify.readNext();
    if(verify.hasError())return ooxml::fail(error,"Edited worksheet is invalid");
    *out=edited.toUtf8();if(error)error->clear();return true;
}


// Expand the worksheet's sparse address space, not the physical grid. Only
// optional dimension/spans metadata and the new row are changed.
inline QString scalarAddress(int row,int col){
    QString a;for(int n=col+1;n>0;n=(n-1)/26)a.prepend(QChar(ushort('A'+(n-1)%26)));
    return a+QString::number(row+1);
}
inline bool expandScalarGrid(const QByteArray& xml,int row,int col,QByteArray* out,QString* error=nullptr){
    if(!out||row<0||row>=maxRows||col<0||col>=maxColumns)return ooxml::fail(error,"Invalid target cell");
    if(!plainWorksheetForSave(xml,error))return false;
    const QString source=QString::fromUtf8(xml);
    if(source.toUtf8()!=xml||source.contains(QChar(0)))return ooxml::fail(error,"Only UTF-8 worksheet XML is supported");
    struct Patch {qsizetype start,length;QString text;};
    QVector<Patch> patches;
    auto attr=[&](qsizetype start,qsizetype end,const QString& name,const QString& old,const QString& next){
        if(start<0||end<=start||end>source.size())return false;
        const auto tag=source.mid(start,end-start);
        const QRegularExpression rx(QStringLiteral(R"(\s%1\s*=\s*(['"])([^'"]*)\1)").arg(name));
        const auto m=rx.match(tag);
        if(!m.hasMatch()||m.captured(2)!=old)return false;
        patches.append({start+m.capturedStart(2),m.capturedLength(2),next});
        return true;
    };
    auto empty=[&](qsizetype start,qsizetype end){return start>=0&&end>start&&source.mid(start,end-start).endsWith("/>");};
    QXmlStreamReader r(source);int depth=0,lastRow=-1;
    bool inData=false,seenData=false,seenDimension=false,foundRow=false;
    qsizetype dataStart=-1,dataEnd=-1,rowInsert=-1;
    QString dataPrefix;
    while(!r.atEnd()){
        r.readNext();
        if(r.isDTD())return ooxml::fail(error,"DTD is unsupported");
        if(r.isStartElement()){
            ++depth;const auto name=r.name();const bool own=r.namespaceUri()==spreadsheetNs;
            const qsizetype end=qsizetype(r.characterOffset());
            const qsizetype start=source.lastIndexOf('<',end-1);
            if(depth==2&&own&&name==QLatin1String("dimension")){
                if(seenDimension)return ooxml::fail(error,"Duplicate dimension");
                seenDimension=true;
                const auto old=r.attributes().value("ref").toString();const auto bounds=old.split(':');
                int r1=0,c1=0,r2=0,c2=0;
                if((bounds.size()!=1&&bounds.size()!=2)||!parseAddress(bounds.first(),&r1,&c1)||
                   !parseAddress(bounds.last(),&r2,&c2)||r1>r2||c1>c2)
                    return ooxml::fail(error,"Invalid worksheet dimension");
                if(row<r1||row>r2||col<c1||col>c2){
                    const auto next=scalarAddress(qMin(row,r1),qMin(col,c1))+":"+scalarAddress(qMax(row,r2),qMax(col,c2));
                    if(!attr(start,end,"ref",old,next))return ooxml::fail(error,"Dimension attribute boundary unavailable");
                }
            }
            if(depth==2&&own&&name==QLatin1String("sheetData")){
                if(seenData)return ooxml::fail(error,"Duplicate sheetData");
                seenData=inData=true;dataStart=start;dataEnd=end;
                dataPrefix=r.prefix().isEmpty()?QString():r.prefix().toString()+":";
            }
            if(inData&&depth==3){
                if(!own||name!=QLatin1String("row"))return ooxml::fail(error,"Unsupported sheetData content");
                bool ok=false;const int current=r.attributes().value("r").toInt(&ok)-1;
                if(!ok||current<0||current>=maxRows||current<=lastRow)return ooxml::fail(error,"Invalid row order");
                lastRow=current;
                if(current>row&&rowInsert<0)rowInsert=start;
                if(current==row){
                    foundRow=true;
                    const auto spans=r.attributes().value("spans").toString();
                    if(!spans.isEmpty()){
                        const auto b=spans.split(':');bool aok=false,bok=false;
                        const int a=b.value(0).toInt(&aok),z=b.value(1).toInt(&bok);
                        if(b.size()!=2||!aok||!bok||a<1||z<a||z>maxColumns)
                            return ooxml::fail(error,"Unsupported row spans");
                        if(col+1<a||col+1>z){
                            const auto next=QString::number(qMin(a,col+1))+":"+QString::number(qMax(z,col+1));
                            if(!attr(start,end,"spans",spans,next))return ooxml::fail(error,"Row spans boundary unavailable");
                        }
                    }
                    if(empty(start,end)){
                        const auto prefix=r.prefix().isEmpty()?QString():r.prefix().toString()+":";
                        patches.append({end-2,2,QStringLiteral("></")+prefix+"row>"});
                    }
                }
            }
        }else if(r.isEndElement()){
            if(depth==2&&inData){
                if(rowInsert<0){
                    const auto close=source.lastIndexOf('<',r.characterOffset()-1);
                    if(close>=0&&source.mid(close,2)=="</")rowInsert=close;
                }
                inData=false;
            }
            --depth;
        }
    }
    if(r.hasError()||!seenData)return ooxml::fail(error,"Invalid worksheet data");
    if(!foundRow){
        const auto newRow="<"+dataPrefix+"row r=\""+QString::number(row+1)+"\"></"+dataPrefix+"row>";
        if(empty(dataStart,dataEnd))
            patches.append({dataEnd-2,2,QStringLiteral(">")+newRow+"</"+dataPrefix+"sheetData>"});
        else if(rowInsert>=0)patches.append({rowInsert,0,newRow});
        else return ooxml::fail(error,"New row insertion boundary unavailable");
    }
    std::sort(patches.begin(),patches.end(),[](const Patch& a,const Patch& b){return a.start>b.start;});
    QString edited=source;qsizetype previous=source.size();
    for(const auto& p:patches){
        if(p.start<0||p.length<0||p.start+p.length>previous)return ooxml::fail(error,"Overlapping worksheet patches");
        edited.replace(p.start,p.length,p.text);previous=p.start;
    }
    *out=edited.toUtf8();return true;
}
inline bool patchScalarCell(const QByteArray& xml,int row,int col,const QString& value,
                            QByteArray* out,QString* error=nullptr){
    QByteArray expanded;
    if(!expandScalarGrid(xml,row,col,&expanded,error))return false;
    return patchScalarCellWithinRange(expanded,row,col,value,out,error);
}

}
