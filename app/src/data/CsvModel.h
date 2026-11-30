// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QStringDecoder>
#include <QFile>
#include <QStringList>
#include <QVector>
#include <QHash>
#include <cmath>
#include "../tools/dataassist/DataChecks.h"

namespace dung::data {
struct Table {
    QStringList headers;
    QVector<QStringList> rows;
};
// Explicit delimiter selection, RFC-style quoted fields, embedded newlines,
// UTF-8 BOM and strict rectangular validation. Never evaluate cell formulas.
inline bool parseCsv(QString text,QChar delimiter,Table* out,QString* why=nullptr){
    auto fail=[&](const QString& reason){if(why)*why=reason;return false;};
    if(!out||text.size()>16*1024*1024||text.isEmpty()||
        (delimiter!=','&&delimiter!=';'&&delimiter!='\t'))return fail(QStringLiteral("Dữ liệu trống hoặc vượt giới hạn."));
    if(text.startsWith(QChar(0xFEFF)))text.remove(0,1);
    Table t;QStringList row;QString field;bool quoted=false,closed=false,started=false;
    qsizetype cells=0;
    auto endField=[&](){row.append(field);field.clear();started=false;closed=false;return row.size()<=128&&++cells<=2000000;};
    auto endRow=[&](){
        if(!endField())return false;
        if(t.headers.isEmpty())t.headers=row;
        else {if(row.size()!=t.headers.size()||t.rows.size()>=100000)return false;t.rows.append(row);}
        row.clear();return true;
    };
    for(qsizetype i=0;i<text.size();++i){
        const auto c=text[i];
        if(quoted){
            if(c=='"'){
                if(i+1<text.size()&&text[i+1]=='"'){field+='"';++i;}
                else {quoted=false;closed=true;}
            }else field+=c;
        }else if(c==delimiter){if(!endField())return fail(QStringLiteral("Quá nhiều ô hoặc cột."));}
        else if(c=='\r'||c=='\n'){
            if(c=='\r'&&i+1<text.size()&&text[i+1]=='\n')++i;
            if(!endRow())return fail(QStringLiteral("Số cột không đều hoặc quá nhiều dòng."));
        }else{
            if(closed)return fail(QStringLiteral("Ký tự sau dấu ngoặc kép không hợp lệ."));
            if(c=='"'){if(started)return fail(QStringLiteral("Dấu ngoặc kép không hợp lệ."));quoted=true;started=true;}
            else {field+=c;started=true;}
        }
        if(field.size()>65536)return fail(QStringLiteral("Ô dữ liệu quá dài."));
    }
    if(quoted)return fail(QStringLiteral("Thiếu dấu ngoặc kép đóng."));
    if(started||closed||!field.isEmpty()||!row.isEmpty())if(!endRow())return fail(QStringLiteral("Số cột không đều."));
    if(t.headers.isEmpty()||t.rows.isEmpty())return fail(QStringLiteral("Cần tiêu đề và ít nhất một dòng dữ liệu."));
    *out=std::move(t);if(why)why->clear();return true;
}
inline bool readCsv(const QString& path,QChar delimiter,Table* out,QString* why){
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly)||f.size()>16LL*1024*1024){if(why)*why=QStringLiteral("Không đọc được tệp hoặc vượt 16 MiB.");return false;}
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString text=decoder(f.readAll());
    if(decoder.hasError()){if(why)*why=QStringLiteral("Tệp không phải UTF-8. Hãy lưu lại dưới dạng CSV UTF-8.");return false;}
    return parseCsv(text,delimiter,out,why);
}
struct Group {
    QString label;int rows=0,numeric=0,skipped=0;double sum=0,min=0,max=0;
};
struct Summary { QVector<Group> groups;int rows=0,numeric=0,skipped=0;double sum=0;bool ok=false; };
inline Summary summarize(const Table& t,int groupCol,int numberCol,bool vi,const QString& filter={}){
    Summary s;
    if(groupCol<0||groupCol>=t.headers.size()||numberCol<-1||numberCol>=t.headers.size())return s;
    QHash<QString,int> indices;
    for(const auto& row:t.rows){
        if(row.size()!=t.headers.size())return {};
        if(!filter.isEmpty()){
            bool match=false;for(const auto& cell:row)if(cell.contains(filter,Qt::CaseInsensitive)){match=true;break;}
            if(!match)continue;
        }
        QString label=row[groupCol];if(label.isEmpty())label=QStringLiteral("(Trống)");
        if(!indices.contains(label)){
            if(indices.size()>=10000)return {};
            indices.insert(label,int(s.groups.size()));Group g;g.label=label;s.groups.append(g);
        }
        auto& g=s.groups[indices.value(label)];++g.rows;++s.rows;
        if(numberCol<0)continue;
        const auto v=dataassist::parseNumber(row[numberCol],vi);
        if(!v.ok||v.ambiguous){++g.skipped;++s.skipped;continue;}
        if(!g.numeric)g.min=g.max=v.value;
        else {g.min=qMin(g.min,v.value);g.max=qMax(g.max,v.value);}
        ++g.numeric;++s.numeric;g.sum+=v.value;s.sum+=v.value;
        if(!std::isfinite(g.sum)||!std::isfinite(s.sum))return {};
    }
    s.ok=true;return s;
}
}
