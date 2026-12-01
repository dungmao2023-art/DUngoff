// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "NativeCellEdit.h"
#include <functional>
#include <optional>
#include <QAbstractTableModel>
#include <QVariant>
namespace dung::excel {
inline QString columnName(int column){
    if(column<0||column>=maxColumns)return {};
    QString name;
    for(int n=column+1;n>0;n=(n-1)/26)name.prepend(QChar(ushort('A'+(n-1)%26)));
    return name;
}
inline QString cellAddress(int row,int column){
    return row>=0&&row<maxRows?columnName(column)+QString::number(row+1):QString{};
}
class NativeGridModel final:public QAbstractTableModel{
public:
    explicit NativeGridModel(QObject* parent=nullptr):QAbstractTableModel(parent){}
    void setSheet(NativeSheetData data){
        beginResetModel();m_data=std::move(data);endResetModel();
    }
    int rowCount(const QModelIndex& parent={})const override{return parent.isValid()?0:maxRows;}
    int columnCount(const QModelIndex& parent={})const override{return parent.isValid()?0:maxColumns;}
    QVariant data(const QModelIndex& index,int role=Qt::DisplayRole)const override{
        if(!index.isValid())return {};
        const auto* c=m_data.cell(index.row(),index.column());
        if(!c)return {};
        if(role==Qt::EditRole)return formulaOrValue(index);
        if(role==Qt::DisplayRole){
            if(c->type=="b")return c->value=="1"?QStringLiteral("TRUE"):QStringLiteral("FALSE");
            if(c->type.isEmpty()||c->type=="n")return formattedNumber(c->value,c->style,m_data.formats);
            return c->value;
        }
        if(role==Qt::ToolTipRole&&!c->formula.isEmpty())return QStringLiteral("=")+c->formula;
        if(role==Qt::TextAlignmentRole&&(c->type.isEmpty()||c->type=="n"))
            return int(Qt::AlignRight|Qt::AlignVCenter);
        return {};
    }
    QVariant headerData(int section,Qt::Orientation orientation,int role=Qt::DisplayRole)const override{
        if(role!=Qt::DisplayRole)return {};
        if(orientation==Qt::Horizontal)return columnName(section);
        return section+1;
    }
    std::function<bool(const QModelIndex&,const QString&)> editRequested;
    Qt::ItemFlags flags(const QModelIndex& ix)const override{
        auto f=QAbstractTableModel::flags(ix);
        if(editRequested&&ix.isValid()){
            const auto* c=storedCell(ix);
            if(!c||(c->formula.isEmpty()&&(c->type.isEmpty()||c->type=="n"||c->type=="inlineStr")))f|=Qt::ItemIsEditable;
        }
        return f;
    }
    bool setData(const QModelIndex& ix,const QVariant& value,int role=Qt::EditRole)override{
        return role==Qt::EditRole&&ix.isValid()&&editRequested&&editRequested(ix,value.toString());
    }
    bool restoreCell(const QModelIndex& ix,const std::optional<NativeCell>& cell){
        if(!ix.isValid())return false;
        const auto key=cellKey(ix.row(),ix.column());
        if(cell)m_data.cells.insert(key,*cell);else m_data.cells.remove(key);
        emit dataChanged(ix,ix,{Qt::DisplayRole,Qt::EditRole,Qt::ToolTipRole,Qt::TextAlignmentRole});
        return true;
    }
    const NativeCell* storedCell(const QModelIndex& index)const{
        return index.isValid()?m_data.cell(index.row(),index.column()):nullptr;
    }
    bool setPlainValue(const QModelIndex& index,const QString& value){
        if(!index.isValid())return false;
        auto it=m_data.cells.find(cellKey(index.row(),index.column()));
        if(it==m_data.cells.end()||!it->formula.isEmpty()||
           !(it->type.isEmpty()||it->type=="n"||it->type=="inlineStr"))return false;
        it->value=value;
        emit dataChanged(index,index,{Qt::DisplayRole,Qt::ToolTipRole});
        return true;
    }
    QString rawValue(const QModelIndex& index)const{
        const auto* c=storedCell(index);
        if(!c)return {};
        if(c->type=="b")return c->value=="1"?QStringLiteral("TRUE"):QStringLiteral("FALSE");
        return c->value;
    }
    QString formulaOrValue(const QModelIndex& index)const{
        if(!index.isValid())return {};
        const auto* c=m_data.cell(index.row(),index.column());
        if(!c)return {};
        if(!c->formula.isEmpty())return QStringLiteral("=")+c->formula;
        return rawValue(index);
    }
private:
    NativeSheetData m_data;
};
}
