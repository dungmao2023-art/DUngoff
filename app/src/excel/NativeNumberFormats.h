// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "../ooxml/Package.h"
#include <QDate>
#include <QTime>
#include <QLocale>
#include <QVector>
#include <cmath>
namespace dung::excel {
// Read-only format catalogue. Unknown/custom complex formats deliberately
// display the stored value rather than approximate Excel's full grammar.
struct NativeNumberFormats {
    QVector<int> cellXfs;
    QHash<int,QString> custom;
    bool date1904=false;
    int formatId(int style)const{return style>=0&&style<cellXfs.size()?cellXfs.at(style):0;}
};
inline bool parseNumberFormats(const QByteArray& xml,NativeNumberFormats* out,QString* error=nullptr){
    if(!out)return ooxml::fail(error,"Missing style output");
    NativeNumberFormats next;next.date1904=out->date1904;
    const QString ns="http://schemas.openxmlformats.org/spreadsheetml/2006/main";
    QXmlStreamReader r(xml);int depth=0;bool root=false,formats=false,xfs=false,seenXfs=false,seenFormats=false;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return ooxml::fail(error,"DTD is unsupported");
        if(r.isStartElement()){
            ++depth;const bool own=r.namespaceUri()==ns;const auto name=r.name();
            if(depth==1){root=own&&name==QLatin1String("styleSheet");if(!root)return ooxml::fail(error,"Invalid style sheet");}
            if(depth==2&&own&&name==QLatin1String("numFmts")){
                if(seenFormats)return ooxml::fail(error,"Duplicate numFmts");
                formats=seenFormats=true;
            }
            if(depth==2&&own&&name==QLatin1String("cellXfs")){
                if(seenXfs)return ooxml::fail(error,"Duplicate cellXfs");
                xfs=seenXfs=true;
            }
            if(depth==3&&own&&formats&&name==QLatin1String("numFmt")){
                bool ok=false;const int id=r.attributes().value("numFmtId").toInt(&ok);
                const auto code=r.attributes().value("formatCode").toString();
                if(!ok||id<164||code.isEmpty()||code.size()>512||next.custom.contains(id)||next.custom.size()>=4096)
                    return ooxml::fail(error,"Invalid custom number format");
                next.custom.insert(id,code);
            }
            if(depth==3&&own&&xfs&&name==QLatin1String("xf")){
                const auto a=r.attributes().value("numFmtId");bool ok=false;
                const int id=a.isEmpty()?0:a.toInt(&ok);
                if((!a.isEmpty()&&!ok)||id<0||next.cellXfs.size()>=65536)return ooxml::fail(error,"Invalid cell style");
                next.cellXfs.append(id);
            }
        }else if(r.isEndElement()){if(depth==2){formats=false;xfs=false;}--depth;}
    }
    if(!root||r.hasError())return ooxml::fail(error,"Malformed styles XML");
    *out=std::move(next);if(error)error->clear();return true;
}
inline QString excelDateDisplay(double value,bool date1904,const QString& pattern,bool timeOnly=false){
    if(!std::isfinite(value)||value<0||value>2958465)return {};
    qint64 serial=qint64(std::floor(value));
    int seconds=int(std::llround((value-std::floor(value))*86400.0));
    if(seconds==86400){++serial;seconds=0;}
    const auto time=QTime(0,0).addSecs(seconds);
    if(timeOnly)return time.toString(pattern);
    // Excel's fictitious 1900-02-29 cannot be represented by QDate.
    if(!date1904&&serial==60){
        if(pattern=="yyyy-MM-dd")return "1900-02-29";
        if(pattern=="dd/MM/yyyy")return "29/02/1900";
        if(pattern=="M/d/yy")return "2/29/00";
        return {};
    }
    const auto date=(date1904?QDate(1904,1,1):QDate(1899,12,31)).addDays(serial-(!date1904&&serial>60?1:0));
    if(!date.isValid()||date.year()>9999)return {};
    if(pattern=="M/d/yy H:mm")return date.toString("M/d/yy")+" "+time.toString("H:mm");
    return date.toString(pattern);
}
inline QString formattedNumber(const QString& raw,int style,const NativeNumberFormats& formats){
    const int id=formats.formatId(style);
    if(id==0||id==49||raw.isEmpty())return raw;
    bool ok=false;const double n=raw.toDouble(&ok);
    if(!ok||!std::isfinite(n))return raw;
    QLocale locale(QLocale::English,QLocale::UnitedStates);
    auto fixed=[&](int decimals,bool group,double value){
        QLocale l=locale;
        if(!group)l.setNumberOptions(QLocale::OmitGroupSeparator);
        // Avoid huge allocations/display strings from unusual values.
        return std::abs(value)<=1e18?l.toString(value,'f',decimals):raw;
    };
    auto date=[&](const QString& pattern,bool timeOnly=false){
        const auto value=excelDateDisplay(n,formats.date1904,pattern,timeOnly);return value.isEmpty()?raw:value;
    };
    switch(id){
    case 1:return fixed(0,false,n);
    case 2:return fixed(2,false,n);
    case 3:return fixed(0,true,n);
    case 4:return fixed(2,true,n);
    case 9:case 10:if(std::abs(n)>1e16)return raw;return fixed(id==9?0:2,false,n*100)+"%";
    case 11:return QString::number(n,'E',2);
    case 14:return date("M/d/yy");
    case 15:return date("d-MMM-yy");
    case 16:return date("d-MMM");
    case 17:return date("MMM-yy");
    case 18:return date("h:mm AP",true);
    case 19:return date("h:mm:ss AP",true);
    case 20:return date("H:mm",true);
    case 21:return date("H:mm:ss",true);
    case 22:return date("M/d/yy H:mm");
    default:break;
    }
    const auto code=formats.custom.value(id);
    if(code=="yyyy-mm-dd")return date("yyyy-MM-dd");
    if(code=="dd/mm/yyyy")return date("dd/MM/yyyy");
    if(code=="0%")return std::abs(n)<=1e16?fixed(0,false,n*100)+"%":raw;
    if(code=="0.00%")return std::abs(n)<=1e16?fixed(2,false,n*100)+"%":raw;
    if(code=="#,##0"||code=="#,##0.00")return fixed(code.endsWith(".00")?2:0,true,n);
    if(code=="0"||code=="0.00")return fixed(code.endsWith(".00")?2:0,false,n);
    if(code=="#,##0\" ₫\""||code=="#,##0\" đ\"")
        return std::abs(n)<=1e18?fixed(0,true,n)+(code.contains(QChar(0x20ab))?QStringLiteral(" ₫"):QStringLiteral(" đ")):raw;
    if(code=="\"$\"#,##0.00")return std::abs(n)<=1e18?(n<0?"-$":"$")+fixed(2,true,std::abs(n)):raw;
    return raw;
}
}
