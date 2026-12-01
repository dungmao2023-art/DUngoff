// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "NativeCellSave.h"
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
        if(row>=maxRows||col>=maxColumns||changes.size()>=64)return false;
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
    if(!out||changes.isEmpty()||changes.size()>64||
       qint64(source.size())*changes.size()>32LL*1024*1024)
        return ooxml::fail(error,"Batch exceeds current XML processing budget");
    QByteArray xml=source;
    QSet<quint64> keys;
    for(const auto& c:changes){
        if(c.row<0||c.row>=maxRows||c.column<0||c.column>=maxColumns||
           keys.contains(cellKey(c.row,c.column)))return ooxml::fail(error,"Invalid or repeated cell in batch");
        keys.insert(cellKey(c.row,c.column));
        QByteArray next;
        if(!patchScalarCell(xml,c.row,c.column,c.replacement,&next,error))return false;
        xml=std::move(next);
    }
    *out=std::move(xml);if(error)error->clear();return true;
}
}
