// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "../ooxml/Package.h"
#include "NativeNumberFormats.h"
#include <QFileInfo>
#include <QDateTime>
#include <QVector>
#include <QStringList>
namespace dung::excel {
inline const QString spreadsheetNs=QStringLiteral("http://schemas.openxmlformats.org/spreadsheetml/2006/main");
inline const QString officeRelNs=QStringLiteral("http://schemas.openxmlformats.org/officeDocument/2006/relationships");
inline constexpr int maxRows=1048576,maxColumns=16384;
inline quint64 cellKey(int row,int column){return (quint64(row)<<14)|quint64(column);}
inline bool parseAddress(const QString& a,int* row,int* column){
    int i=0,c=0,r=0;
    while(i<a.size()&&a[i]>='A'&&a[i]<='Z'){
        c=c*26+a[i++].unicode()-'A'+1;if(c>maxColumns)return false;
    }
    if(c==0||i>=a.size()||a[i]=='0')return false;
    while(i<a.size()&&a[i]>='0'&&a[i]<='9'){
        r=r*10+a[i++].unicode()-'0';if(r>maxRows)return false;
    }
    if(i!=a.size()||r<1)return false;
    *row=r-1;*column=c-1;return true;
}
struct NativeCell {QString value,formula,type;int style=0;};
struct NativeSheet {
    QString name,part;bool hidden=false;
};
struct NativeSheetData {
    QHash<quint64,NativeCell> cells;
    int rows=0,columns=0;
    NativeNumberFormats formats;
    double defaultRowPoints=15,defaultColumnChars=8.43;
    QHash<int,double> rowPoints,columnChars;
    QSet<int> hiddenRows,hiddenColumns;
    bool geometryLimited=false;
    const NativeCell* cell(int row,int column)const{
        if(row<0||row>=maxRows||column<0||column>=maxColumns)return nullptr;
        const auto it=cells.constFind(cellKey(row,column));
        return it==cells.cend()?nullptr:&it.value();
    }
};
// Sparse, read-only worksheet model. Parse only the requested worksheet,
// never allocate a full million-row grid. Cached formula results are data,
// not a recalculation engine. Unsupported structures stay in the source.
class NativeWorkbook {
public:
    bool open(const QString& path,QString* error=nullptr){
        NativeWorkbook next;
        next.m_path=QFileInfo(path).absoluteFilePath();
        QFileInfo info(next.m_path);
        if(!info.isFile())return ooxml::fail(error,"Workbook not found");
        next.m_size=info.size();next.m_mtime=info.lastModified().toMSecsSinceEpoch();
        if(!next.m_zip.open(next.m_path,error)||!ooxml::uniqueEntries(next.m_zip,error))return false;
        QByteArray xml;QHash<QString,ooxml::Relationship> rels;
        const QString workbook="xl/workbook.xml";
        if(!ooxml::readPart(next.m_zip,ooxml::relationshipPart(workbook),&xml,error)||
           !ooxml::relationships(xml,workbook,&rels,error)||
           !ooxml::readPart(next.m_zip,workbook,&xml,error))return false;
        QXmlStreamReader r(xml);int depth=0;bool root=false,inSheets=false;
        QSet<QString> names,parts;
        while(!r.atEnd()){
            r.readNext();if(r.isDTD())return ooxml::fail(error,"DTD is unsupported");
            if(r.isStartElement()){
                if(++depth==1){root=r.namespaceUri()==spreadsheetNs&&r.name()==QLatin1String("workbook");if(!root)return ooxml::fail(error,"Invalid workbook root");}
                if(depth==2&&r.namespaceUri()==spreadsheetNs&&r.name()==QLatin1String("workbookPr")){
                    const auto date=r.attributes().value("date1904");next.m_formats.date1904=date==QLatin1String("1")||date==QLatin1String("true");
                }
                if(depth==2&&r.namespaceUri()==spreadsheetNs&&r.name()==QLatin1String("sheets"))inSheets=true;
                if(inSheets&&depth==3&&r.namespaceUri()==spreadsheetNs&&r.name()==QLatin1String("sheet")){
                    const auto a=r.attributes();const auto rel=rels.value(a.value(officeRelNs,"id").toString());
                    const auto name=a.value("name").toString();const auto state=a.value("state");
                    if(rel.type!=officeRelNs+"/worksheet")continue; // chartsheets not grid data
                    if(name.isEmpty()||names.contains(name.toCaseFolded())||parts.contains(rel.target)||
                       rel.external||rel.target.isEmpty()||!next.m_zip.find(rel.target))
                        return ooxml::fail(error,"Invalid worksheet relationship");
                    names.insert(name.toCaseFolded());parts.insert(rel.target);
                    next.m_sheets.append({name,rel.target,state==QLatin1String("hidden")||state==QLatin1String("veryHidden")});
                }
            }else if(r.isEndElement()){if(depth==2)inSheets=false;--depth;}
        }
        if(r.hasError()||!root||next.m_sheets.isEmpty())return ooxml::fail(error,"No readable worksheets");
        for(const auto& rel:rels)if(rel.type==officeRelNs+"/sharedStrings"){
            if(!next.m_stringsPart.isEmpty()||rel.external||rel.target.isEmpty())
                return ooxml::fail(error,"Invalid shared strings relationship");
            next.m_stringsPart=rel.target;
        }
        QString stylePart;
        for(const auto& rel:rels)if(rel.type==officeRelNs+"/styles"){
            if(!stylePart.isEmpty()||rel.external||rel.target.isEmpty())return ooxml::fail(error,"Invalid styles relationship");
            stylePart=rel.target;
        }
        if(!stylePart.isEmpty()){
            if(!ooxml::readPart(next.m_zip,stylePart,&xml,error,4LL*1024*1024)||
               !parseNumberFormats(xml,&next.m_formats,error))return false;
        }
        if(!next.sourcePresent())return ooxml::fail(error,"Workbook changed during open");
        *this=std::move(next);if(error)error->clear();return true;
    }
    const QVector<NativeSheet>& sheets()const{return m_sheets;}
    bool sourcePresent()const{
        const QFileInfo i(m_path);
        return !m_path.isEmpty()&&i.isFile()&&i.size()==m_size&&i.lastModified().toMSecsSinceEpoch()==m_mtime;
    }
    bool readSheet(int index,NativeSheetData* out,QString* error=nullptr){
        if(!out||index<0||index>=m_sheets.size()||!sourcePresent())return ooxml::fail(error,"Invalid sheet or workbook changed");
        QByteArray xml;
        if(!ooxml::readPart(m_zip,m_sheets[index].part,&xml,error,64LL*1024*1024))return false;
        NativeSheetData result;result.formats=m_formats;
        QXmlStreamReader r(xml);int depth=0;bool root=false,inData=false,inRow=false,inCell=false;
        NativeCell cell;int row=-1,column=-1;qsizetype textBudget=0;
        int columnGeometryBudget=65536;
        while(!r.atEnd()){
            r.readNext();if(r.isDTD())return ooxml::fail(error,"DTD is unsupported");
            if(r.isStartElement()){
                if(++depth==1){root=r.namespaceUri()==spreadsheetNs&&r.name()==QLatin1String("worksheet");if(!root)return ooxml::fail(error,"Invalid worksheet root");}
                if(depth==2&&r.namespaceUri()==spreadsheetNs&&r.name()==QLatin1String("sheetData"))inData=true;
                if(r.namespaceUri()==spreadsheetNs){
                    const auto a=r.attributes();
                    if(depth==2&&r.name()==QLatin1String("sheetFormatPr")){
                        bool ok=false;const double h=a.value("defaultRowHeight").toDouble(&ok);
                        if(ok&&std::isfinite(h)&&h>0&&h<=409)result.defaultRowPoints=h;
                        const double w=a.value("defaultColWidth").toDouble(&ok);
                        if(ok&&std::isfinite(w)&&w>0&&w<=255)result.defaultColumnChars=w;
                    }
                    if(depth==3&&r.name()==QLatin1String("col")&&!inData){
                        bool aok=false,bok=false,wok=false;
                        const int first=a.value("min").toInt(&aok),last=a.value("max").toInt(&bok);
                        const double width=a.value("width").toDouble(&wok);
                        const auto hidden=a.value("hidden");
                        if(aok&&bok&&first>=1&&last>=first&&last<=maxColumns){
                            if(last-first+1>columnGeometryBudget)result.geometryLimited=true;
                            else{
                            columnGeometryBudget-=last-first+1;
                            for(int c=first-1;c<last;++c){
                                if(wok&&std::isfinite(width)&&width>=0&&width<=255)result.columnChars.insert(c,width);
                                if(hidden==QLatin1String("1")||hidden==QLatin1String("true"))result.hiddenColumns.insert(c);
                            }
                            }
                        }
                    }
                    if(inData&&depth==3&&r.name()==QLatin1String("row")){
                        inRow=true;
                        bool rok=false,hok=false;const int rr=a.value("r").toInt(&rok)-1;
                        const double h=a.value("ht").toDouble(&hok);
                        const auto hidden=a.value("hidden");
                        if(rok&&rr>=0&&rr<maxRows){
                            const bool hide=hidden==QLatin1String("1")||hidden==QLatin1String("true");
                            const bool custom=hok&&std::isfinite(h)&&h>=0&&h<=409;
                            if(hide||custom){
                                if(result.hiddenRows.size()+result.rowPoints.size()>=10000)result.geometryLimited=true;
                                else{if(hide)result.hiddenRows.insert(rr);if(custom)result.rowPoints.insert(rr,h);}
                            }
                        }
                    }
                }
                if(inRow&&depth==4&&r.namespaceUri()==spreadsheetNs&&r.name()==QLatin1String("c")){
                    const auto a=r.attributes();
                    if(!parseAddress(a.value("r").toString(),&row,&column))return ooxml::fail(error,"Invalid cell address");
                    cell={};cell.type=a.value("t").toString();cell.style=a.value("s").toInt();inCell=true;
                }else if(inCell&&depth==5&&r.namespaceUri()==spreadsheetNs&&(r.name()==QLatin1String("v")||r.name()==QLatin1String("f"))){
                    const bool formula=r.name()==QLatin1String("f");
                    const auto value=r.readElementText();--depth;
                    if(formula)cell.formula=value;else cell.value=value;
                }else if(inCell&&cell.type=="inlineStr"&&r.namespaceUri()==spreadsheetNs&&r.name()==QLatin1String("t")){
                    cell.value+=r.readElementText();--depth;
                }
            }else if(r.isEndElement()){
                if(depth==4&&inCell){
                    if(cell.type=="s"){
                        if(!loadStrings(error))return false;
                        bool ok=false;const int i=cell.value.toInt(&ok);
                        if(!ok||i<0||i>=m_strings.size())return ooxml::fail(error,"Invalid shared string index");
                        cell.value=m_strings.at(i);
                    }
                    textBudget+=cell.value.size()+cell.formula.size();
                    if(textBudget>32*1024*1024||result.cells.size()>=500000)
                        return ooxml::fail(error,"Native worksheet exceeds memory budget");
                    const auto key=cellKey(row,column);
                    if(result.cells.contains(key))return ooxml::fail(error,"Duplicate cell address");
                    result.cells.insert(key,std::move(cell));result.rows=qMax(result.rows,row+1);result.columns=qMax(result.columns,column+1);
                    inCell=false;
                }
                if(depth==3)inRow=false;if(depth==2)inData=false;--depth;
            }
        }
        if(r.hasError()||!root||!sourcePresent())return ooxml::fail(error,"Worksheet changed or malformed");
        *out=std::move(result);if(error)error->clear();return true;
    }
private:
    bool loadStrings(QString* error){
        if(m_stringsLoaded)return true;
        if(m_stringsPart.isEmpty())return ooxml::fail(error,"Shared strings missing");
        QByteArray xml;
        if(!ooxml::readPart(m_zip,m_stringsPart,&xml,error,64LL*1024*1024))return false;
        QStringList values;QString value;qsizetype budget=0;
        QXmlStreamReader r(xml);int depth=0;bool root=false,inString=false,phonetic=false;
        while(!r.atEnd()){
            r.readNext();if(r.isDTD())return ooxml::fail(error,"DTD is unsupported");
            if(r.isStartElement()){
                if(++depth==1){root=r.namespaceUri()==spreadsheetNs&&r.name()==QLatin1String("sst");if(!root)return ooxml::fail(error,"Invalid shared string root");}
                if(depth==2&&r.namespaceUri()==spreadsheetNs&&r.name()==QLatin1String("si")){inString=true;value.clear();}
                if(inString&&depth==3&&r.name()==QLatin1String("rPh"))phonetic=true;
                if(inString&&!phonetic&&r.namespaceUri()==spreadsheetNs&&r.name()==QLatin1String("t")){
                    value+=r.readElementText();--depth;
                }
            }else if(r.isEndElement()){
                if(depth==3)phonetic=false;
                if(depth==2&&inString){
                    budget+=value.size();
                    if(budget>32*1024*1024||values.size()>=500000)return ooxml::fail(error,"Shared string memory budget");
                    values.append(value);inString=false;
                }
                --depth;
            }
        }
        if(r.hasError()||!root)return ooxml::fail(error,"Malformed shared strings");
        m_strings=std::move(values);m_stringsLoaded=true;return true;
    }
    QString m_path,m_stringsPart;ft::ZipReader m_zip;
    QVector<NativeSheet> m_sheets;QStringList m_strings;NativeNumberFormats m_formats;
    bool m_stringsLoaded=false;qint64 m_size=-1,m_mtime=-1;
};
}
