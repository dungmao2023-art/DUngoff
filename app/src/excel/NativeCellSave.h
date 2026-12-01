// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "NativeStyleEdit.h"
#include "../word/PageMargins.h"
#include <QFileInfo>
#include <QTemporaryDir>
namespace dung::excel {
// Publish a new file only. Workbooks with formulas, charts, tables, pivot
// caches, signatures or other dependency-bearing data are intentionally
// left to the full editor until native calculation and dependency QA exist.
inline bool savePlainCellCopy(const QString& source,const QByteArray& expected,int sheetIndex,
                              const QVector<PlainCellChange>& changes,const QString& destination,
                              QString* error=nullptr,const NativeGeometryChanges& geometry={},const NativeStyleChanges& styles={}){
    if(expected.size()!=32||ooxml::fingerprint(source)!=expected||(changes.isEmpty()&&geometry.empty()&&styles.isEmpty())||changes.size()>nativeEditLimit)
        return ooxml::fail(error,"Source changed or invalid edit batch");
    const QFileInfo target(destination);
    if(target.exists()||target.isSymLink()||!destination.endsWith(".xlsx",Qt::CaseInsensitive))
        return ooxml::fail(error,"Choose a new XLSX destination");
    NativeWorkbook book;ft::ZipReader zip;
    if(!book.open(source,error)||!zip.open(source,error)||!ooxml::uniqueEntries(zip,error))return false;
    if(sheetIndex<0||sheetIndex>=book.sheets().size())return ooxml::fail(error,"Invalid worksheet");
    for(const auto& entry:zip.entries()){
        const auto name=entry.name.toLower();
        if(name.startsWith("_xmlsignatures/")||name.startsWith("xl/charts/")||
           name.startsWith("xl/pivot")||name.startsWith("xl/tables/")||
           name.startsWith("xl/externallinks/")||name.startsWith("xl/querytables/")||
           name.startsWith("xl/metadata")||name.startsWith("xl/richdata/")||
           name.contains("vbaproject")||name=="xl/calcchain.xml"||name=="xl/connections.xml")
            return ooxml::fail(error,"Workbook has dependent features; use the full editor");
    }
    QByteArray edited;
    for(int i=0;i<book.sheets().size();++i){
        QByteArray xml;
        if(!ooxml::readPart(zip,book.sheets().at(i).part,&xml,error,64LL*1024*1024)||
           !plainWorksheetForSave(xml,error))return false;
        if(i==sheetIndex)edited=std::move(xml);
    }
    QMap<quint64,PlainCellChange> lastChanges;
    for(const auto& change:changes){
        if(change.row<0||change.row>=maxRows||change.column<0||change.column>=maxColumns)
            return ooxml::fail(error,"Invalid edited cell address");
        lastChanges.insert(cellKey(change.row,change.column),change);
    }
    QVector<PlainCellChange> batch;
    for(const auto& change:lastChanges)batch.append(change);
    QByteArray patched;
    if(!batch.isEmpty()){
        if(!patchScalarBatch(edited,batch,&patched,error))return false;
        edited=std::move(patched);
    }
    if(!geometry.empty()){
        if(!patchNativeGeometry(edited,geometry,&patched,error))return false;
        edited=std::move(patched);
    }
    if(!styles.isEmpty()){
        NativeSheetData original;
        if(!book.readSheet(sheetIndex,&original,error)||
           !patchNativeStyles(edited,styles,original.formats.cellXfs.size(),&patched,error))return false;
        edited=std::move(patched);
    }
    if(ooxml::fingerprint(source)!=expected)return ooxml::fail(error,"Source changed during edit");
    const auto part=book.sheets().at(sheetIndex).part;
    QTemporaryDir stage(target.absolutePath()+"/.dung-native-XXXXXX");
    if(!stage.isValid())return ooxml::fail(error,"Cannot create staging directory");
    const auto staged=stage.filePath("verified.xlsx");
    if(!dung::word::replaceZipEntries(source,staged,{{part,edited}},error))return false;
    if(ooxml::fingerprint(source)!=expected){return ooxml::fail(error,"Source changed during save");}
    NativeWorkbook check;NativeSheetData data;
    if(!check.open(staged,error)||!check.readSheet(sheetIndex,&data,error)){
        return false;
    }
    QHash<quint64,QString> last;
    for(const auto& change:changes)last.insert(cellKey(change.row,change.column),change.replacement);
    for(auto it=last.cbegin();it!=last.cend();++it){
        const int row=int(it.key()>>14),column=int(it.key()&16383);
        const auto* cell=data.cell(row,column);
        QString type;
        if(!scalarInput(it.value(),&type)||!cell||cell->value!=it.value()||
           (type=="n"?!(cell->type.isEmpty()||cell->type=="n"):cell->type!=type)){
            return ooxml::fail(error,"Saved cell verification failed");
        }
    }
    for(auto it=geometry.rows.cbegin();it!=geometry.rows.cend();++it){
        if(std::abs(data.rowPoints.value(it.key(),-1)-it.value())>0.000001){return ooxml::fail(error,"Saved row height verification failed");}
    }
    for(auto it=geometry.columns.cbegin();it!=geometry.columns.cend();++it){
        if(std::abs(data.columnChars.value(it.key(),-1)-it.value())>0.000001){return ooxml::fail(error,"Saved column width verification failed");}
    }
    for(auto it=styles.cbegin();it!=styles.cend();++it){
        const auto* cell=data.cell(int(it.key()>>14),int(it.key()&16383));
        if(!cell||cell->style!=it.value()){return ooxml::fail(error,"Saved cell style verification failed");}
    }
    if(ooxml::fingerprint(source)!=expected)return ooxml::fail(error,"Source changed during verification");
    if(QFileInfo::exists(destination)||QFileInfo(destination).isSymLink()||!QFile::rename(staged,destination))
        return ooxml::fail(error,"Cannot publish verified XLSX without overwriting");
    if(error)error->clear();return true;
}
}
