// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "NativeCellEdit.h"
#include <QDate>
namespace dung::excel {
// One small transaction, shared by paste and fill. Refuse partial writes,
// ragged rows, formula input and an unbounded clipboard.
inline bool parseGridTsv(const QString& input,int firstRow,int firstCol,
                         QVector<PlainCellChange>* out,QString* error=nullptr){
    if(!out||input.isEmpty()||input.size()>1024*1024||firstRow<0||firstCol<0||
       firstRow>=maxRows||firstCol>=maxColumns)return ooxml::fail(error,"Invalid clipboard or start cell");
    QVector<PlainCellChange> changes;
    int row=firstRow,col=firstCol,width=-1;
    QString value;bool quoted=false,closed=false;
    auto cell=[&]{
        if(row>=maxRows||col>=maxColumns||changes.size()>=nativeEditLimit)return false;
        QString type;
        if(!scalarInput(value,&type,error))return false;
        changes.append({row,col++,value});value.clear();closed=false;return true;
    };
    auto finishRow=[&]{
        const int count=col-firstCol;
        if(width<0)width=count;
        if(width!=count)return false;
        ++row;col=firstCol;return true;
    };
    bool ended=false;
    for(qsizetype i=0;i<input.size();++i){
        const auto ch=input[i];ended=false;
        if(quoted){
            if(ch=='"'){
                if(i+1<input.size()&&input[i+1]=='"'){value+='"';++i;}
                else{quoted=false;closed=true;}
            }else value+=ch;
            continue;
        }
        if(ch=='\t'||ch=='\n'||ch=='\r'){
            if(!cell())return ooxml::fail(error,"Clipboard exceeds limits or contains unsupported input");
            if(ch!='\t'){
                if(ch=='\r'&&i+1<input.size()&&input[i+1]=='\n')++i;
                if(!finishRow())return ooxml::fail(error,"Clipboard rows must have equal length");
                ended=true;
            }
        }else if(ch=='"'&&value.isEmpty()&&!closed)quoted=true;
        else if(closed||ch=='"')return ooxml::fail(error,"Invalid quoted clipboard value");
        else value+=ch;
        if(value.size()>32767)return ooxml::fail(error,"Cell is too long");
    }
    if(quoted)return ooxml::fail(error,"Unclosed quoted clipboard value");
    if(!ended&&(!cell()||!finishRow()))return ooxml::fail(error,"Clipboard exceeds limits or is not rectangular");
    if(changes.isEmpty())return ooxml::fail(error,"Empty clipboard");
    *out=std::move(changes);if(error)error->clear();return true;
}
inline bool verifyGridBatch(const QByteArray& source,const QVector<PlainCellChange>& changes,
                            QByteArray* out,QString* error=nullptr){
    return patchScalarBatch(source,changes,out,error);
}
// Two explicit seeds define the series; do not guess dates from arbitrary
// text or silently turn leading-zero identifiers into numbers.
inline bool extendGridSeries(const QString& first,const QString& second,int count,
                             QStringList* out,QString* error=nullptr){
    if(!out||count<1||count>nativeEditLimit)return ooxml::fail(error,"Invalid series length");
    QStringList result;result.reserve(count);
    auto iso=[](const QString& s){
        const auto d=QDate::fromString(s,Qt::ISODate);
        return d.isValid()&&d.toString(Qt::ISODate)==s?d:QDate{};
    };
    const auto aDate=iso(first),bDate=iso(second);
    if(aDate.isValid()&&bDate.isValid()){
        const auto step=aDate.daysTo(bDate);
        for(int i=1;i<=count;++i){
            const auto next=bDate.addDays(step*i);
            if(!next.isValid()||next.year()<1||next.year()>9999)return ooxml::fail(error,"Date series out of range");
            result.append(next.toString(Qt::ISODate));
        }
    }else{
        static const QRegularExpression suffix(QStringLiteral(R"(\A(.*?)([0-9]{1,12})\z)"));
        const auto a=suffix.match(first),b=suffix.match(second);
        QString numberTypeA,numberTypeB;
        const bool bothNumeric=scalarInput(first,&numberTypeA)&&scalarInput(second,&numberTypeB)&&numberTypeA=="n"&&numberTypeB=="n";
        bool code=!bothNumeric&&a.hasMatch()&&b.hasMatch()&&a.captured(1)==b.captured(1)&&
            (!a.captured(1).isEmpty()||a.captured(2).startsWith('0')&&a.captured(2).size()>1||
             b.captured(2).startsWith('0')&&b.captured(2).size()>1);
        // A plain signed number is not an identifier.
        if(code&&(a.captured(1)=="-"||a.captured(1)=="+"))code=false;
        if(code){
            const qint64 start=a.captured(2).toLongLong(),end=b.captured(2).toLongLong(),step=end-start;
            const int width=int(qMax(a.captured(2).size(),b.captured(2).size()));
            for(int i=1;i<=count;++i){
                const qint64 n=end+step*i;
                if(n<0||n>999999999999LL)return ooxml::fail(error,"Identifier series out of range");
                result.append(b.captured(1)+QString::number(n).rightJustified(width,'0'));
            }
        }else{
            QString ta,tb;bool aok=false,bok=false;
            const double x=first.toDouble(&aok),y=second.toDouble(&bok);
            if(!scalarInput(first,&ta)||!scalarInput(second,&tb)||ta!="n"||tb!="n"||!aok||!bok)
                return ooxml::fail(error,"Choose two numeric, ISO date, or matching identifier seeds");
            const double step=y-x;
            for(int i=1;i<=count;++i){
                const double n=y+step*i;
                if(!std::isfinite(n))return ooxml::fail(error,"Numeric series out of range");
                result.append(QString::number(n,'g',15));
            }
        }
    }
    for(const auto& v:result){QString type;if(!scalarInput(v,&type,error))return false;}
    *out=std::move(result);if(error)error->clear();return true;
}

}
