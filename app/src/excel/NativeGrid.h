// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "NativeCellEdit.h"
#include <functional>
#include <optional>
#include <QAbstractTableModel>
#include <QVariant>
#include <QFont>
#include <QColor>
#include <QBrush>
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
        return visualData(*c,role);
    }
    QVariant visualData(const NativeCell& cell,int role)const{
        const auto* c=&cell;
        if(role==Qt::DisplayRole){
            if(c->type=="b")return c->value=="1"?QStringLiteral("TRUE"):QStringLiteral("FALSE");
            if(c->type.isEmpty()||c->type=="n")return formattedNumber(c->value,c->style,m_data.formats);
            return c->value;
        }
        if(role==Qt::ToolTipRole&&!c->formula.isEmpty())return QStringLiteral("=")+c->formula;
        const auto* visual=m_data.formats.visual(c->style);
        if(visual){
            if(visual->font>=0&&visual->font<m_data.formats.fonts.size()){
                const auto& font=m_data.formats.fonts.at(visual->font);
                if(role==Qt::FontRole){
                    QFont f;
                    if(!font.family.isEmpty())f.setFamily(font.family);
                    if(font.pointSize>0)f.setPointSizeF(font.pointSize);
                    f.setBold(font.bold);f.setItalic(font.italic);f.setUnderline(font.underline);f.setStrikeOut(font.strike);
                    return f;
                }
                if(role==Qt::ForegroundRole&&!font.rgb.isEmpty())return QBrush(QColor(font.rgb));
            }
            if(role==Qt::BackgroundRole&&visual->fill>=0&&visual->fill<m_data.formats.fills.size()){
                const auto& fill=m_data.formats.fills.at(visual->fill);
                if(!fill.rgb.isEmpty())return QBrush(QColor(fill.rgb));
            }
        }
        if(role==Qt::TextAlignmentRole){
            Qt::Alignment horizontal=(c->type.isEmpty()||c->type=="n")?Qt::AlignRight:Qt::AlignLeft;
            Qt::Alignment vertical=Qt::AlignVCenter;
            if(visual){
                if(visual->horizontal=="left")horizontal=Qt::AlignLeft;
                else if(visual->horizontal=="right")horizontal=Qt::AlignRight;
                else if(visual->horizontal=="center")horizontal=Qt::AlignHCenter;
                if(visual->vertical=="top")vertical=Qt::AlignTop;
                else if(visual->vertical=="bottom")vertical=Qt::AlignBottom;
            }
            return int(horizontal|vertical);
        }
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
        emit dataChanged(ix,ix,{Qt::DisplayRole,Qt::EditRole,Qt::ToolTipRole,Qt::TextAlignmentRole,Qt::FontRole,Qt::ForegroundRole,Qt::BackgroundRole});
        return true;
    }
    int styleCount()const{return int(m_data.formats.cellXfs.size());}
    QString styleDescription(int style)const{
        if(style<0||style>=styleCount())return {};
        QStringList parts{QStringLiteral("#%1").arg(style)};
        const int id=m_data.formats.formatId(style);
        QString number=m_data.formats.custom.value(id);
        if(number.isEmpty()){
            switch(id){
            case 0:number=QStringLiteral("General");break;
            case 1:case 2:case 3:case 4:number=QStringLiteral("Number");break;
            case 9:case 10:number=QStringLiteral("Percent");break;
            case 14:case 15:case 16:case 17:case 22:number=QStringLiteral("Date");break;
            case 18:case 19:case 20:case 21:number=QStringLiteral("Time");break;
            case 49:number=QStringLiteral("Text");break;
            default:number=QStringLiteral("Format %1").arg(id);break;
            }
        }
        parts.append(number);
        if(const auto* v=m_data.formats.visual(style)){
            if(v->font>=0&&v->font<m_data.formats.fonts.size()){
                const auto& f=m_data.formats.fonts.at(v->font);
                if(!f.family.isEmpty())parts.append(f.family);
                if(f.pointSize>0)parts.append(QString::number(f.pointSize)+" pt");
                if(f.bold)parts.append(QStringLiteral("Bold"));
                if(f.italic)parts.append(QStringLiteral("Italic"));
                if(!f.rgb.isEmpty())parts.append(f.rgb);
            }
            if(v->fill>=0&&v->fill<m_data.formats.fills.size()&&!m_data.formats.fills.at(v->fill).rgb.isEmpty())
                parts.append(m_data.formats.fills.at(v->fill).rgb);
            if(!v->horizontal.isEmpty())parts.append(v->horizontal);
            if(v->wrap)parts.append(QStringLiteral("Wrap"));
        }
        return parts.join(QStringLiteral(" · "));
    }
    QVariant stylePreview(const QModelIndex& ix,int style,int role)const{
        if(style<0||style>=styleCount())return {};
        NativeCell sample;
        if(const auto* c=storedCell(ix))sample=*c;
        else{sample.type="n";sample.value="1234.5";}
        sample.style=style;
        return visualData(sample,role);
    }

    bool wraps(const QModelIndex& index)const{
        const auto* cell=storedCell(index);
        const auto* visual=cell?m_data.formats.visual(cell->style):nullptr;
        return visual&&visual->wrap;
    }
    const NativeBorderStyle* borderStyle(const QModelIndex& index)const{
        const auto* cell=storedCell(index);
        const auto* visual=cell?m_data.formats.visual(cell->style):nullptr;
        return visual&&visual->border>=0&&visual->border<m_data.formats.borders.size()?
            &m_data.formats.borders.at(visual->border):nullptr;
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
