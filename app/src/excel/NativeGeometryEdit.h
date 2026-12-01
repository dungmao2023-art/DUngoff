// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "NativeCellEdit.h"
#include <optional>
namespace dung::excel {
struct NativeGeometryChanges {
    QMap<int,double> rows,columns; // zero-based, points / Excel character units
    bool empty()const{return rows.isEmpty()&&columns.isEmpty();}
};
inline constexpr int nativeGeometryLimit=256;
// Replace a verified attribute value or insert a missing attribute into
// a start tag. Other attributes and namespaces are retained.
inline bool geometryAttribute(QString* tag,const QString& name,const QString& value){
    if(!tag||!tag->endsWith('>'))return false;
    const QRegularExpression rx(QStringLiteral(R"((\s%1\s*=\s*)(['"])([^'"]*)\2)").arg(name));
    const auto m=rx.match(*tag);
    if(m.hasMatch()){tag->replace(m.capturedStart(3),m.capturedLength(3),value);return true;}
    const qsizetype at=tag->size()-(tag->endsWith("/>")?2:1);
    tag->insert(at," "+name+"=\""+value+"\"");return true;
}
inline bool patchNativeGeometry(const QByteArray& xml,const NativeGeometryChanges& changes,
                                QByteArray* out,QString* error=nullptr){
    if(!out||changes.empty()||changes.rows.size()+changes.columns.size()>nativeGeometryLimit||
       xml.size()>32LL*1024*1024)return ooxml::fail(error,"Invalid geometry edit");
    for(auto it=changes.rows.cbegin();it!=changes.rows.cend();++it)
        if(it.key()<0||it.key()>=maxRows||!std::isfinite(it.value())||it.value()<=0||it.value()>409)
            return ooxml::fail(error,"Invalid row height");
    for(auto it=changes.columns.cbegin();it!=changes.columns.cend();++it)
        if(it.key()<0||it.key()>=maxColumns||!std::isfinite(it.value())||it.value()<=0||it.value()>255)
            return ooxml::fail(error,"Invalid column width");
    if(!plainWorksheetForSave(xml,error))return false;
    const QString source=QString::fromUtf8(xml);
    if(source.toUtf8()!=xml||source.contains(QChar(0)))return ooxml::fail(error,"Only UTF-8 worksheet XML is supported");
    struct Patch {qsizetype start,length;QString text;};
    QVector<Patch> patches;
    auto add=[&](qsizetype start,qsizetype length,const QString& text){patches.append({start,length,text});};
    auto number=[](double value){return QString::number(value,'g',12);};
    auto prefix=[](const QXmlStreamReader& r){return r.prefix().isEmpty()?QString():r.prefix().toString()+":";};
    auto rowIt=changes.rows.cbegin(),colIt=changes.columns.cbegin();
    const auto rowEnd=changes.rows.cend(),colEnd=changes.columns.cend();
    auto newRows=[&](int until,const QString& p){
        QString text;
        while(rowIt!=rowEnd&&rowIt.key()<until){
            text+="<"+p+"row r=\""+QString::number(rowIt.key()+1)+"\" ht=\""+number(rowIt.value())+"\" customHeight=\"1\"/>";
            ++rowIt;
        }return text;
    };
    auto newCols=[&](int until,const QString& p){
        QString text;
        while(colIt!=colEnd&&colIt.key()<until){
            const auto n=QString::number(colIt.key()+1);
            text+="<"+p+"col min=\""+n+"\" max=\""+n+"\" width=\""+number(colIt.value())+"\" customWidth=\"1\"/>";
            ++colIt;
        }return text;
    };
    QXmlStreamReader r(source);int depth=0,lastRow=-1,lastCol=-1;
    bool inRows=false,inCols=false,seenRows=false,seenCols=false;
    qsizetype rowsStart=-1,rowsTagEnd=-1,colsStart=-1,colsTagEnd=-1;
    QString rowsPrefix,colsPrefix;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return ooxml::fail(error,"DTD is unsupported");
        if(r.isStartElement()){
            ++depth;const bool own=r.namespaceUri()==spreadsheetNs;const auto name=r.name();
            const qsizetype end=qsizetype(r.characterOffset());
            if(depth==2&&own&&name==QLatin1String("cols")){
                if(seenCols||seenRows)return ooxml::fail(error,"Unsupported column order");
                seenCols=inCols=true;colsStart=source.lastIndexOf('<',end-1);colsTagEnd=end;colsPrefix=prefix(r);
            }
            if(inCols&&depth==3&&!changes.columns.isEmpty()){
                if(!own||name!=QLatin1String("col"))return ooxml::fail(error,"Unsupported column metadata");
                bool aok=false,bok=false;
                const int lo=r.attributes().value("min").toInt(&aok)-1,hi=r.attributes().value("max").toInt(&bok)-1;
                if(!aok||!bok||lo<0||hi<lo||hi>=maxColumns||lo<=lastCol)return ooxml::fail(error,"Overlapping column ranges");
                lastCol=hi;
                const qsizetype start=source.lastIndexOf('<',end-1);
                const auto preceding=newCols(lo,colsPrefix);if(!preceding.isEmpty())add(start,0,preceding);
                if(colIt!=colEnd&&colIt.key()<=hi){
                    const auto tag=source.mid(start,end-start);
                    if(!tag.endsWith("/>"))return ooxml::fail(error,"Column element must be self-closing");
                    QString replacement;int at=lo;
                    auto segment=[&](int a,int b,const std::optional<double>& width){
                        if(a>b)return true;
                        auto t=tag;
                        if(!geometryAttribute(&t,"min",QString::number(a+1))||
                           !geometryAttribute(&t,"max",QString::number(b+1)))return false;
                        if(width&&(!geometryAttribute(&t,"width",number(*width))||
                           !geometryAttribute(&t,"customWidth","1")||!geometryAttribute(&t,"bestFit","0")))return false;
                        replacement+=t;return true;
                    };
                    while(colIt!=colEnd&&colIt.key()<=hi){
                        const int c=colIt.key();
                        if(!segment(at,c-1,std::nullopt)||!segment(c,c,colIt.value()))return ooxml::fail(error,"Column edit failed");
                        at=c+1;++colIt;
                    }
                    if(!segment(at,hi,std::nullopt))return ooxml::fail(error,"Column split failed");
                    add(start,end-start,replacement);
                }
            }
            if(depth==2&&own&&name==QLatin1String("sheetData")){
                if(seenRows)return ooxml::fail(error,"Duplicate sheetData");
                seenRows=inRows=true;rowsStart=source.lastIndexOf('<',end-1);rowsTagEnd=end;rowsPrefix=prefix(r);
                if(!seenCols&&!changes.columns.isEmpty())
                    add(rowsStart,0,"<"+rowsPrefix+"cols>"+newCols(maxColumns,rowsPrefix)+"</"+rowsPrefix+"cols>");
            }
            if(inRows&&depth==3&&!changes.rows.isEmpty()){
                if(!own||name!=QLatin1String("row"))return ooxml::fail(error,"Unsupported row metadata");
                bool ok=false;const int row=r.attributes().value("r").toInt(&ok)-1;
                if(!ok||row<0||row>=maxRows||row<=lastRow)return ooxml::fail(error,"Invalid row order");
                lastRow=row;const qsizetype start=source.lastIndexOf('<',end-1);
                const auto preceding=newRows(row,rowsPrefix);if(!preceding.isEmpty())add(start,0,preceding);
                if(rowIt!=rowEnd&&rowIt.key()==row){
                    auto tag=source.mid(start,end-start);
                    if(!geometryAttribute(&tag,"ht",number(rowIt.value()))||!geometryAttribute(&tag,"customHeight","1"))
                        return ooxml::fail(error,"Row height edit failed");
                    add(start,end-start,tag);++rowIt;
                }
            }
        }else if(r.isEndElement()){
            const qsizetype end=qsizetype(r.characterOffset());
            if(depth==2&&inCols){
                const auto tail=newCols(maxColumns,colsPrefix);
                if(!tail.isEmpty()){
                    if(source.mid(colsStart,colsTagEnd-colsStart).endsWith("/>"))
                        add(colsTagEnd-2,2,">"+tail+"</"+colsPrefix+"cols>");
                    else{const auto close=source.lastIndexOf('<',end-1);if(close<0||source.mid(close,2)!="</")return ooxml::fail(error,"Invalid cols boundary");add(close,0,tail);}
                }inCols=false;
            }
            if(depth==2&&inRows){
                const auto tail=newRows(maxRows,rowsPrefix);
                if(!tail.isEmpty()){
                    if(source.mid(rowsStart,rowsTagEnd-rowsStart).endsWith("/>"))
                        add(rowsTagEnd-2,2,">"+tail+"</"+rowsPrefix+"sheetData>");
                    else{const auto close=source.lastIndexOf('<',end-1);if(close<0||source.mid(close,2)!="</")return ooxml::fail(error,"Invalid rows boundary");add(close,0,tail);}
                }inRows=false;
            }--depth;
        }
    }
    if(r.hasError()||!seenRows||rowIt!=rowEnd||colIt!=colEnd)return ooxml::fail(error,"Geometry edits incomplete");
    std::stable_sort(patches.begin(),patches.end(),[](const Patch& a,const Patch& b){return a.start==b.start?a.length<b.length:a.start<b.start;});
    QString edited;edited.reserve(source.size()+4096);qsizetype cursor=0;
    for(const auto& p:patches){
        if(p.start<cursor||p.length<0||p.start+p.length>source.size())return ooxml::fail(error,"Overlapping geometry patches");
        edited+=QStringView(source).mid(cursor,p.start-cursor);edited+=p.text;cursor=p.start+p.length;
    }
    edited+=QStringView(source).mid(cursor);QXmlStreamReader verify(edited);
    while(!verify.atEnd())verify.readNext();
    if(verify.hasError())return ooxml::fail(error,"Invalid edited geometry XML");
    *out=edited.toUtf8();if(error)error->clear();return true;
}
}
