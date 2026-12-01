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
struct NativeFontStyle {
    QString family, rgb;
    double pointSize=0;
    bool bold=false,italic=false,underline=false,strike=false;
};
struct NativeFillStyle {QString rgb;};
struct NativeBorderSide {QString style,rgb;};
struct NativeBorderStyle {NativeBorderSide left,right,top,bottom;};
struct NativeCellVisual {
    int font=-1,fill=-1,border=-1;
    QString horizontal,vertical;
    bool wrap=false;
};
// Only explicit sRGB values are interpreted here; theme/indexed colors
// stay unspecified instead of guessing a workbook's theme.
inline QString nativeRgb(const QXmlStreamAttributes& a){
    auto rgb=a.value("rgb").toString();
    if(rgb.size()==8)rgb=rgb.mid(2);
    if(rgb.size()!=6)return {};
    for(auto c:rgb)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')))return {};
    return "#"+rgb.toUpper();
}
inline bool styleFlag(const QXmlStreamAttributes& a){
    const auto v=a.value("val");return v.isEmpty()||v==QLatin1String("1")||v==QLatin1String("true")||
        v==QLatin1String("single")||v==QLatin1String("double");
}
struct NativeNumberFormats {
    QVector<int> cellXfs;
    QVector<NativeFontStyle> fonts;
    QVector<NativeFillStyle> fills;
    QVector<NativeBorderStyle> borders;
    QVector<NativeCellVisual> visuals;
    const NativeCellVisual* visual(int style)const{return style>=0&&style<visuals.size()?&visuals.at(style):nullptr;}
    QHash<int,QString> custom;
    bool date1904=false;
    int formatId(int style)const{return style>=0&&style<cellXfs.size()?cellXfs.at(style):0;}
};
inline bool parseNumberFormats(const QByteArray& xml,NativeNumberFormats* out,QString* error=nullptr){
    if(!out)return ooxml::fail(error,"Missing style output");
    NativeNumberFormats next;next.date1904=out->date1904;
    const QString ns="http://schemas.openxmlformats.org/spreadsheetml/2006/main";
    QXmlStreamReader r(xml);int depth=0;bool root=false,formats=false,xfs=false,seenXfs=false,seenFormats=false;
    bool fonts=false,fills=false,inFont=false,inFill=false,solid=false;
    NativeFontStyle font;NativeFillStyle fill;
    bool borders=false,inBorder=false;
    NativeBorderStyle border;NativeBorderSide* side=nullptr;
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
            if(depth==2&&own&&name==QLatin1String("fonts"))fonts=true;
            if(depth==2&&own&&name==QLatin1String("fills"))fills=true;
            if(depth==2&&own&&name==QLatin1String("borders"))borders=true;
            if(depth==3&&own&&borders&&name==QLatin1String("border")){inBorder=true;border={};side=nullptr;}
            if(inBorder&&depth==4&&own){
                side=nullptr;
                if(name==QLatin1String("left"))side=&border.left;
                else if(name==QLatin1String("right"))side=&border.right;
                else if(name==QLatin1String("top"))side=&border.top;
                else if(name==QLatin1String("bottom"))side=&border.bottom;
                if(side)side->style=r.attributes().value("style").toString().left(32);
            }
            if(inBorder&&side&&depth==5&&own&&name==QLatin1String("color"))side->rgb=nativeRgb(r.attributes());
            if(depth==3&&own&&fonts&&name==QLatin1String("font")){inFont=true;font={};}
            if(depth==3&&own&&fills&&name==QLatin1String("fill")){inFill=true;fill={};solid=false;}
            if(inFont&&depth==4&&own){
                const auto a=r.attributes();
                if(name==QLatin1String("name"))font.family=a.value("val").toString().left(128);
                else if(name==QLatin1String("sz")){
                    bool ok=false;const double n=a.value("val").toDouble(&ok);
                    if(ok&&std::isfinite(n)&&n>=1&&n<=409)font.pointSize=n;
                }else if(name==QLatin1String("b"))font.bold=styleFlag(a);
                else if(name==QLatin1String("i"))font.italic=styleFlag(a);
                else if(name==QLatin1String("u"))font.underline=styleFlag(a);
                else if(name==QLatin1String("strike"))font.strike=styleFlag(a);
                else if(name==QLatin1String("color"))font.rgb=nativeRgb(a);
            }
            if(inFill&&depth==4&&own&&name==QLatin1String("patternFill"))
                solid=r.attributes().value("patternType")==QLatin1String("solid");
            if(inFill&&solid&&depth==5&&own&&name==QLatin1String("fgColor"))fill.rgb=nativeRgb(r.attributes());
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
                NativeCellVisual v;
                auto readId=[&](const char* key){bool valid=false;const int n=r.attributes().value(QLatin1String(key)).toInt(&valid);return valid&&n>=0?n:-1;};
                v.font=readId("fontId");v.fill=readId("fillId");v.border=readId("borderId");next.visuals.append(v);
            }
            if(depth==4&&own&&xfs&&!next.visuals.isEmpty()&&name==QLatin1String("alignment")){
                auto& v=next.visuals.last();const auto a=r.attributes();
                v.horizontal=a.value("horizontal").toString();v.vertical=a.value("vertical").toString();
                const auto wrap=a.value("wrapText");v.wrap=wrap==QLatin1String("1")||wrap==QLatin1String("true");
            }
        }else if(r.isEndElement()){
            if(depth==3&&inFont){if(next.fonts.size()>=65536)return ooxml::fail(error,"Font catalogue too large");next.fonts.append(font);inFont=false;}
            if(depth==3&&inFill){if(next.fills.size()>=65536)return ooxml::fail(error,"Fill catalogue too large");next.fills.append(fill);inFill=false;}
            if(depth==4)side=nullptr;
            if(depth==3&&inBorder){if(next.borders.size()>=65536)return ooxml::fail(error,"Border catalogue too large");next.borders.append(border);inBorder=false;side=nullptr;}
            if(depth==2){formats=false;xfs=false;fonts=false;fills=false;borders=false;}--depth;
        }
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
