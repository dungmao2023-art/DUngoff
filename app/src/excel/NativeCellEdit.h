// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "NativeWorkbook.h"
#include <QRegularExpression>
#include <cmath>
#include <algorithm>
#include <QMap>
#include <QStringView>
namespace dung::excel {
// Excel numeric cells have at most 15 reliable decimal digits. Keep
// longer literal identifiers as text rather than round them on reopening.
// Count mantissa digits only, ignoring leading zeros and the decimal point.
inline bool nativeNumericPrecisionSafe(const QString& value){
    int digits=0;bool nonzero=false;
    for(const QChar ch:value){
        if(ch=='e'||ch=='E')break;
        if(ch<'0'||ch>'9')continue;
        if(ch!='0')nonzero=true;
        if(nonzero&&++digits>15)return false;
    }
    return true;
}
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
        if(!nativeNumericPrecisionSafe(replacement))
            return ooxml::fail(error,"More than 15 numeric digits; enter as text using the full cell editor");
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
    *type=number.match(value).hasMatch()&&ok&&std::isfinite(n)&&nativeNumericPrecisionSafe(value)
        ?QStringLiteral("n"):QStringLiteral("inlineStr");
    return true;
}
inline QString scalarXml(QString prefix,QString address,QString style,const QString& type,QString value){
    value.replace("&","&amp;");value.replace("<","&lt;");value.replace(">","&gt;");
    const auto c=prefix+"c",v=prefix+"v",is=prefix+"is",t=prefix+"t";
    const auto attributes=QStringLiteral(" r=\"")+address+"\""+(style.isEmpty()?QString():QStringLiteral(" s=\"")+style+"\"");
    if(type=="n")return "<"+c+attributes+"><"+v+">"+value+"</"+v+"></"+c+">";
    return "<"+c+attributes+" t=\"inlineStr\"><"+is+"><"+t+" xml:space=\"preserve\">"+value+"</"+t+"></"+is+"></"+c+">";
}
// Single streaming scan, sorted non-overlapping XML patches, one output
// allocation. Unchanged cell and worksheet bytes are copied verbatim.
inline constexpr int nativeEditLimit=2048;
struct PlainCellChange {int row=-1,column=-1;QString replacement;};
inline QString scalarAddress(int row,int col){
    QString a;for(int n=col+1;n>0;n=(n-1)/26)a.prepend(QChar(ushort('A'+(n-1)%26)));
    return a+QString::number(row+1);
}
inline bool patchScalarBatch(const QByteArray& xml,const QVector<PlainCellChange>& changes,
                             QByteArray* out,QString* error=nullptr){
    if(!out||changes.isEmpty()||changes.size()>nativeEditLimit||xml.size()>32LL*1024*1024)
        return ooxml::fail(error,"Invalid native edit batch");
    if(!plainWorksheetForSave(xml,error))return false;
    const QString source=QString::fromUtf8(xml);
    if(source.toUtf8()!=xml||source.contains(QChar(0)))return ooxml::fail(error,"Only UTF-8 worksheet XML is supported");
    struct Value {QString type,text;};
    using Columns=QMap<int,Value>;
    QMap<int,Columns> rows;
    int minRow=maxRows,maxRow=-1,minCol=maxColumns,maxCol=-1;qsizetype total=0;
    for(const auto& c:changes){
        QString type;
        if(c.row<0||c.row>=maxRows||c.column<0||c.column>=maxColumns||
           !scalarInput(c.replacement,&type,error))return ooxml::fail(error,"Invalid scalar edit");
        if(rows[c.row].contains(c.column))return ooxml::fail(error,"Duplicate batch cell");
        total+=c.replacement.size();
        if(total>1024*1024)return ooxml::fail(error,"Edit text budget exceeded");
        rows[c.row].insert(c.column,{type,c.replacement});
        minRow=qMin(minRow,c.row);maxRow=qMax(maxRow,c.row);minCol=qMin(minCol,c.column);maxCol=qMax(maxCol,c.column);
    }
    struct Patch {qsizetype start,length;QString text;};
    QVector<Patch> patches;
    auto add=[&](qsizetype start,qsizetype length,const QString& text){
        // Neighboring insertions at the same boundary preserve document order.
        if(length==0&&!patches.isEmpty()&&patches.last().start==start&&patches.last().length==0)
            patches.last().text+=text;
        else patches.append({start,length,text});
    };
    auto attr=[&](qsizetype start,qsizetype end,const QString& name,const QString& old,const QString& next){
        if(start<0||end<=start||end>source.size())return false;
        const QRegularExpression rx(QStringLiteral(R"(\s%1\s*=\s*(['"])([^'"]*)\1)").arg(name));
        const auto m=rx.match(source.mid(start,end-start));
        if(!m.hasMatch()||m.captured(2)!=old)return false;
        add(start+m.capturedStart(2),m.capturedLength(2),next);return true;
    };
    auto empty=[&](qsizetype start,qsizetype end){return start>=0&&end>start&&source.mid(start,end-start).endsWith("/>");};
    auto prefixOf=[](const QXmlStreamReader& r){return r.prefix().isEmpty()?QString():r.prefix().toString()+":";};
    auto cellXml=[&](const QString& prefix,int row,int col,const QString& style,const Value& value){
        return scalarXml(prefix,scalarAddress(row,col),style,value.type,value.text);
    };
    auto rowIt=rows.cbegin();const auto rowEnd=rows.cend();
    auto missingRows=[&](int until,const QString& prefix){
        QString result;
        while(rowIt!=rowEnd&&rowIt.key()<until){
            result+="<"+prefix+"row r=\""+QString::number(rowIt.key()+1)+"\">";
            for(auto c=rowIt.value().cbegin();c!=rowIt.value().cend();++c)
                result+=cellXml(prefix,rowIt.key(),c.key(),{},c.value());
            result+="</"+prefix+"row>";++rowIt;
        }
        return result;
    };
    Columns active;auto colIt=active.cbegin();
    int depth=0,lastRow=-1,currentRow=-1,lastCol=-1;
    bool inData=false,seenData=false,seenDimension=false,editingRow=false,target=false,allowed=true;
    qsizetype dataStart=-1,dataEnd=-1,rowStart=-1,rowTagEnd=-1,cellStart=-1;
    QString dataPrefix,rowPrefix,style;
    QXmlStreamReader r(source);
    auto missingCells=[&](int until){
        QString result;
        while(colIt!=active.cend()&&colIt.key()<until){
            result+=cellXml(rowPrefix,currentRow,colIt.key(),{},colIt.value());++colIt;
        }
        return result;
    };
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return ooxml::fail(error,"DTD is unsupported");
        if(r.isStartElement()){
            ++depth;const auto name=r.name();const bool own=r.namespaceUri()==spreadsheetNs;
            const qsizetype end=qsizetype(r.characterOffset());
            if(depth==2&&own&&name==QLatin1String("dimension")){
                if(seenDimension)return ooxml::fail(error,"Duplicate dimension");
                seenDimension=true;
                const auto old=r.attributes().value("ref").toString();const auto bounds=old.split(':');
                int a=0,b=0,c=0,d=0;
                if((bounds.size()!=1&&bounds.size()!=2)||!parseAddress(bounds.first(),&a,&b)||
                   !parseAddress(bounds.last(),&c,&d)||a>c||b>d)return ooxml::fail(error,"Invalid dimension");
                if(minRow<a||maxRow>c||minCol<b||maxCol>d){
                    const auto next=scalarAddress(qMin(a,minRow),qMin(b,minCol))+":"+scalarAddress(qMax(c,maxRow),qMax(d,maxCol));
                    if(!attr(source.lastIndexOf('<',end-1),end,"ref",old,next))return ooxml::fail(error,"Dimension boundary unavailable");
                }
            }
            if(depth==2&&own&&name==QLatin1String("sheetData")){
                if(seenData)return ooxml::fail(error,"Duplicate sheetData");
                inData=seenData=true;dataStart=source.lastIndexOf('<',end-1);dataEnd=end;dataPrefix=prefixOf(r);
            }
            if(inData&&depth==3){
                if(!own||name!=QLatin1String("row"))return ooxml::fail(error,"Unsupported sheetData content");
                bool ok=false;currentRow=r.attributes().value("r").toInt(&ok)-1;
                if(!ok||currentRow<0||currentRow>=maxRows||currentRow<=lastRow)return ooxml::fail(error,"Invalid row order");
                lastRow=currentRow;lastCol=-1;
                rowStart=source.lastIndexOf('<',end-1);rowTagEnd=end;
                const auto preceding=missingRows(currentRow,dataPrefix);
                if(!preceding.isEmpty())add(rowStart,0,preceding);
                editingRow=rowIt!=rowEnd&&rowIt.key()==currentRow;
                if(editingRow){
                    active=rowIt.value();++rowIt;colIt=active.cbegin();rowPrefix=prefixOf(r);
                    const auto spans=r.attributes().value("spans").toString();
                    if(!spans.isEmpty()){
                        const auto b=spans.split(':');bool aok=false,bok=false;
                        const int lo=b.value(0).toInt(&aok),hi=b.value(1).toInt(&bok);
                        if(b.size()!=2||!aok||!bok||lo<1||hi<lo||hi>maxColumns)return ooxml::fail(error,"Unsupported row spans");
                        const int a=qMin(lo,active.firstKey()+1),z=qMax(hi,active.lastKey()+1);
                        if((a!=lo||z!=hi)&&!attr(rowStart,end,"spans",spans,QString::number(a)+":"+QString::number(z)))
                            return ooxml::fail(error,"Row spans boundary unavailable");
                    }
                }
            }
            if(editingRow&&depth==4){
                if(!own||name!=QLatin1String("c"))return ooxml::fail(error,"Unsupported row content");
                int rr=0,cc=0;
                if(!parseAddress(r.attributes().value("r").toString(),&rr,&cc)||rr!=currentRow||cc<=lastCol)
                    return ooxml::fail(error,"Invalid cell order");
                lastCol=cc;cellStart=source.lastIndexOf('<',end-1);
                const auto preceding=missingCells(cc);
                if(!preceding.isEmpty())add(cellStart,0,preceding);
                target=colIt!=active.cend()&&colIt.key()==cc;
                if(target){
                    style=r.attributes().value("s").toString();
                    const auto old=r.attributes().value("t").toString();
                    allowed=old.isEmpty()||old=="n"||old=="inlineStr";
                    for(const auto& a:r.attributes()){
                        const auto key=a.qualifiedName();
                        if(key!=QLatin1String("r")&&key!=QLatin1String("s")&&key!=QLatin1String("t"))allowed=false;
                    }
                    if(!style.isEmpty()){bool ok=false;const int n=style.toInt(&ok);if(!ok||n<0||QString::number(n)!=style)allowed=false;}
                }
            }else if(target){
                if(!own||!((depth==5&&(name==QLatin1String("v")||name==QLatin1String("is")))||
                    (depth==6&&name==QLatin1String("t"))))allowed=false;
            }
        }else if(r.isEndElement()){
            const qsizetype end=qsizetype(r.characterOffset());
            if(depth==4&&target){
                if(!allowed||cellStart<0||end<=cellStart)return ooxml::fail(error,"Cell requires the full editor");
                add(cellStart,end-cellStart,cellXml(rowPrefix,currentRow,colIt.key(),style,colIt.value()));++colIt;target=false;
            }
            if(depth==3&&editingRow){
                const auto tail=missingCells(maxColumns);
                if(!tail.isEmpty()){
                    if(empty(rowStart,rowTagEnd))add(rowTagEnd-2,2,">"+tail+"</"+rowPrefix+"row>");
                    else{
                        const auto close=source.lastIndexOf('<',end-1);
                        if(close<0||source.mid(close,2)!="</")return ooxml::fail(error,"Row boundary unavailable");
                        add(close,0,tail);
                    }
                }
                editingRow=false;
            }
            if(depth==2&&inData){
                const auto tail=missingRows(maxRows,dataPrefix);
                if(!tail.isEmpty()){
                    if(empty(dataStart,dataEnd))add(dataEnd-2,2,">"+tail+"</"+dataPrefix+"sheetData>");
                    else{
                        const auto close=source.lastIndexOf('<',end-1);
                        if(close<0||source.mid(close,2)!="</")return ooxml::fail(error,"Sheet boundary unavailable");
                        add(close,0,tail);
                    }
                }
                inData=false;
            }
            --depth;
        }
    }
    if(r.hasError()||!seenData||rowIt!=rowEnd)return ooxml::fail(error,"Invalid worksheet data");
    std::stable_sort(patches.begin(),patches.end(),[](const Patch& a,const Patch& b){
        return a.start==b.start?a.length<b.length:a.start<b.start;
    });
    QString edited;edited.reserve(source.size()+total+changes.size()*100);
    qsizetype cursor=0;
    for(const auto& p:patches){
        if(p.start<cursor||p.length<0||p.start+p.length>source.size())return ooxml::fail(error,"Overlapping XML patches");
        edited+=QStringView(source).mid(cursor,p.start-cursor);edited+=p.text;cursor=p.start+p.length;
    }
    edited+=QStringView(source).mid(cursor);
    QXmlStreamReader verify(edited);while(!verify.atEnd())verify.readNext();
    if(verify.hasError())return ooxml::fail(error,"Edited worksheet is invalid");
    *out=edited.toUtf8();if(error)error->clear();return true;
}
inline bool patchScalarCell(const QByteArray& xml,int row,int col,const QString& value,
                            QByteArray* out,QString* error=nullptr){
    return patchScalarBatch(xml,{{row,col,value}},out,error);
}
}
