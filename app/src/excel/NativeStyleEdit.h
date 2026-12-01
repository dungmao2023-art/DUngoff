// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "NativeGeometryEdit.h"
namespace dung::excel {
// Apply an existing workbook cellXf without rewriting its value or style
// catalogue. Do not synthesize styles or modify shared strings.
using NativeStyleChanges=QMap<quint64,int>;
inline bool patchNativeStyles(const QByteArray& xml,const NativeStyleChanges& changes,int styleCount,
                              QByteArray* out,QString* error=nullptr){
    if(!out||changes.isEmpty()||changes.size()>nativeEditLimit||styleCount<=0||
       xml.size()>32LL*1024*1024)return ooxml::fail(error,"Invalid style batch");
    for(auto it=changes.cbegin();it!=changes.cend();++it)
        if(it.key()>=quint64(maxRows)*maxColumns||it.value()<0||it.value()>=styleCount)
            return ooxml::fail(error,"Invalid style reference");
    if(!plainWorksheetForSave(xml,error))return false;
    const QString source=QString::fromUtf8(xml);
    if(source.toUtf8()!=xml||source.contains(QChar(0)))return ooxml::fail(error,"Only UTF-8 worksheet XML is supported");
    QXmlStreamReader r(source);int depth=0;bool inData=false,inRow=false;
    qsizetype cursor=0;QString edited;edited.reserve(source.size()+changes.size()*12);
    QSet<quint64> found;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return ooxml::fail(error,"DTD is unsupported");
        if(r.isStartElement()){
            ++depth;const bool own=r.namespaceUri()==spreadsheetNs;const auto name=r.name();
            if(depth==2&&own&&name==QLatin1String("sheetData"))inData=true;
            if(inData&&depth==3&&own&&name==QLatin1String("row"))inRow=true;
            if(inRow&&depth==4&&own&&name==QLatin1String("c")){
                int row=0,col=0;
                if(!parseAddress(r.attributes().value("r").toString(),&row,&col))
                    return ooxml::fail(error,"Invalid cell address");
                const auto key=cellKey(row,col);const auto it=changes.constFind(key);
                if(it==changes.cend())continue;
                if(found.contains(key)||r.attributes().hasAttribute("cm")||r.attributes().hasAttribute("vm"))
                    return ooxml::fail(error,"Unsupported or duplicate styled cell");
                const qsizetype end=qsizetype(r.characterOffset()),start=source.lastIndexOf('<',end-1);
                if(start<cursor||end<=start||end>source.size())return ooxml::fail(error,"Invalid cell tag boundary");
                auto tag=source.mid(start,end-start);
                if(!geometryAttribute(&tag,"s",QString::number(it.value())))
                    return ooxml::fail(error,"Cannot apply cell style");
                edited+=QStringView(source).mid(cursor,start-cursor);edited+=tag;
                cursor=end;found.insert(key);
            }
        }else if(r.isEndElement()){
            if(depth==3)inRow=false;if(depth==2)inData=false;--depth;
        }
    }
    if(r.hasError()||found.size()!=changes.size())return ooxml::fail(error,"Style target cell missing or worksheet malformed");
    edited+=QStringView(source).mid(cursor);
    QXmlStreamReader verify(edited);while(!verify.atEnd())verify.readNext();
    if(verify.hasError())return ooxml::fail(error,"Edited style XML is invalid");
    *out=edited.toUtf8();if(error)error->clear();return true;
}
}
