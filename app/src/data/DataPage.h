// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "CsvModel.h"
#include "../shell/CreativeStyle.h"
#include <QTabWidget>
#include "../tableutil/XlsxSource.h"
#include <QInputDialog>
#include <QWidget>
#include <QAbstractTableModel>
#include <QTableView>
#include <QHeaderView>
#include <QSortFilterProxyModel>
#include <QElapsedTimer>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QPageLayout>
#include <QPageSize>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QComboBox>
#include <QCheckBox>
#include <QPixmap>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QFile>
#include <QLineEdit>
#include <QPushButton>
#include <QFileDialog>
#include <QMessageBox>
#include <QTimer>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QLocale>
#include <QFileInfo>
#include <QFontMetrics>
#include <algorithm>
#include <functional>
namespace dung::data {
class GroupModel final:public QAbstractTableModel {
public:
    using QAbstractTableModel::QAbstractTableModel;
    int rowCount(const QModelIndex& p={})const override{return p.isValid()?0:int(summary.groups.size());}
    int columnCount(const QModelIndex& p={})const override{return p.isValid()?0:7;}
    QVariant headerData(int i,Qt::Orientation o,int role)const override{
        if(role!=Qt::DisplayRole)return {};
        if(o==Qt::Vertical)return i+1;
        static const QStringList labels{QStringLiteral("Nhóm"),QStringLiteral("Số dòng"),QStringLiteral("Số hợp lệ"),QStringLiteral("Tổng"),QStringLiteral("Trung bình"),QStringLiteral("Nhỏ nhất"),QStringLiteral("Lớn nhất")};
        return labels.value(i);
    }
    QVariant data(const QModelIndex& i,int role)const override{
        if(!i.isValid()||i.row()<0||i.row()>=summary.groups.size())return {};
        if(role==Qt::TextAlignmentRole&&i.column()>0)return int(Qt::AlignRight|Qt::AlignVCenter);
        if(role!=Qt::DisplayRole&&role!=Qt::UserRole)return {};
        const auto& g=summary.groups[i.row()];
        if(i.column()==0)return g.label;
        if(i.column()==1)return g.rows;
        if(i.column()==2)return g.numeric;
        if(!g.numeric)return {};
        const double v=i.column()==3?g.sum:i.column()==4?g.sum/g.numeric:i.column()==5?g.min:g.max;
        if(role==Qt::UserRole)return v;
        return QLocale(QLocale::Vietnamese).toString(v,'g',12);
    }
    void setSummary(Summary s){beginResetModel();summary=std::move(s);endResetModel();}
    Summary summary;
};
class Bars final:public QWidget {
public:
    explicit Bars(QWidget* p=nullptr):QWidget(p){setMinimumHeight(180);setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);}
    void setSummary(const Summary& s,int metric,int type=0){
        groups=s.groups;mode=metric;kind=type;pieError.clear();slices.clear();
        if(mode!=0)groups.erase(std::remove_if(groups.begin(),groups.end(),[](const Group& g){return g.numeric==0;}),groups.end());
        if(kind==1){
            if(mode>1)pieError=QStringLiteral("Biểu đồ tròn chỉ dùng cho tổng hoặc số dòng.");
            double maximum=0;
            for(const auto& g:groups){if(value(g)<0)pieError=QStringLiteral("Biểu đồ tròn không dùng cho giá trị âm.");maximum=qMax(maximum,value(g));}
            if(maximum<=0&&pieError.isEmpty())pieError=QStringLiteral("Không có tổng dương để tính tỷ trọng.");
            if(pieError.isEmpty()){
                std::stable_sort(groups.begin(),groups.end(),[&](const Group& a,const Group& b){return value(a)>value(b);});
                double total=0;for(const auto& g:groups)total+=value(g)/maximum;
                double other=0;for(qsizetype i=0;i<groups.size();++i){
                    const double weight=(value(groups[i])/maximum)/total;if(weight<=0)continue;
                    if(i<9)slices.append({groups[i].label,weight});else other+=weight;
                }
                if(other>0)slices.append({QStringLiteral("Nhóm còn lại"),other});
            }
        }else if(kind==2){
            // Source group order, not ranked order or inferred time sequence.
            if(groups.size()>12)groups.resize(12);
        }else{
            std::stable_sort(groups.begin(),groups.end(),[&](const Group& a,const Group& b){return std::abs(value(a))>std::abs(value(b));});
            if(groups.size()>10)groups.resize(10);
        }
        setProperty("chartKind",kind);setProperty("pieError",pieError);setProperty("pieSlices",slices.size());update();
    }
    void paintChart(QPainter& p,const QRectF& target)const{
        if(target.isEmpty())return;
        p.save();p.translate(target.topLeft());p.scale(target.width()/500.,target.height()/280.);
        drawChart(p,500,280);p.restore();
    }
protected:
    void paintEvent(QPaintEvent*)override{QPainter p(this);drawChart(p,width(),height());}
private:
    void drawChart(QPainter& p,int w,int h)const{
        p.setRenderHint(QPainter::Antialiasing);p.fillRect(QRect(0,0,w,h),QColor("#F8FAFC"));
        p.setPen(QColor("#24344C"));QFont f=font();f.setPixelSize(12);f.setBold(true);p.setFont(f);
        const QStringList names{QStringLiteral("Số dòng"),QStringLiteral("Tổng"),QStringLiteral("Trung bình"),QStringLiteral("Nhỏ nhất"),QStringLiteral("Lớn nhất")};
        p.drawText(QRect(14,8,w-28,26),Qt::AlignLeft|Qt::AlignVCenter,p.fontMetrics().elidedText(names.value(mode)+(kind==1?QStringLiteral(" · Tỷ trọng toàn bộ"):kind==2?QStringLiteral(" · 12 nhóm đầu theo thứ tự nguồn"):QStringLiteral(" · Top 10 (trị tuyệt đối)")),Qt::ElideRight,qMax(1,w-28)));
        f.setBold(false);p.setFont(f);
        if(groups.isEmpty()){p.drawText(QRect(0,0,w,h),Qt::AlignCenter,QStringLiteral("Chưa có dữ liệu biểu đồ"));return;}
        if(kind==1){drawPie(p,w,h);return;}
        if(kind==2){drawLine(p,w,h);return;}
        const int labelWidth=qMin(150,w/3),valueWidth=qMin(96,w/4);
        const QRectF plot(labelWidth+12,40,qMax(1,w-labelWidth-valueWidth-32),qMax(1,h-50));
        double low=0,high=0;for(const auto& g:groups){low=qMin(low,value(g));high=qMax(high,value(g));}
        if(low==high)high=1;
        // Normalize first to avoid overflow when positive and negative values are large.
        const double scale=qMax(std::abs(low),std::abs(high));
        const double lo=low/scale,hi=high/scale;
        const auto coordinate=[&](double v){return plot.left()+plot.width()*(v/scale-lo)/(hi-lo);};
        const qreal zero=coordinate(0);
        p.setPen(QColor("#B8C5D6"));p.drawLine(QPointF(zero,plot.top()),QPointF(zero,plot.bottom()));
        const qreal step=plot.height()/groups.size();
        for(int i=0;i<groups.size();++i){
            const auto& g=groups[i];const qreal y=plot.top()+i*step;
            const qreal end=coordinate(value(g));
            p.setPen(Qt::NoPen);p.setBrush(value(g)<0?QColor("#B86042"):QColor("#287C92"));
            p.drawRoundedRect(QRectF(qMin(zero,end),y+3,qAbs(end-zero),qMax(qreal(1),step-6)),3,3);
            p.setPen(QColor("#24344C"));p.drawText(QRectF(10,y,labelWidth,step),Qt::AlignVCenter|Qt::AlignLeft,p.fontMetrics().elidedText(g.label,Qt::ElideRight,labelWidth-8));
            p.drawText(QRectF(plot.right()+6,y,valueWidth,step),Qt::AlignVCenter|Qt::AlignRight,QLocale(QLocale::Vietnamese).toString(value(g),'g',8));
        }
    }
    void drawPie(QPainter& p,int w,int h)const{
        if(!pieError.isEmpty()){p.drawText(QRect(12,40,w-24,h-50),Qt::AlignCenter|Qt::TextWordWrap,pieError);return;}
        const QColor colors[]={QColor("#287C92"),QColor("#315B98"),QColor("#D09A39"),QColor("#8D6BA8"),QColor("#4C9A72"),QColor("#B86042"),QColor("#739DBA"),QColor("#A3A344"),QColor("#A97191"),QColor("#8993A4")};
        const int diameter=qMax(1,qMin(w/2-14,h-48));
        const QRectF circle(8,40+(h-48-diameter)/2.,diameter,diameter);
        int start=90*16,used=0;
        const int x=w/2+4;const qreal step=qMax(qreal(1),(h-44.)/qMax(1,int(slices.size())));
        for(int i=0;i<slices.size();++i){
            const auto& s=slices[i];const int span=i==slices.size()-1?5760-used:qBound(0,qRound(s.second*5760),5760-used);
            p.setPen(Qt::NoPen);p.setBrush(colors[i]);p.drawPie(circle,start,-span);start-=span;used+=span;
            const qreal y=38+i*step;p.fillRect(QRectF(x,y+step/2-4,8,8),colors[i]);p.setPen(QColor("#24344C"));
            const QString pct=QLocale(QLocale::Vietnamese).toString(s.second*100,'f',1)+"%";
            const int labelWidth=qMax(1,w-x-62);
            p.drawText(QRectF(x+12,y,labelWidth,step),Qt::AlignVCenter,p.fontMetrics().elidedText(s.first,Qt::ElideRight,labelWidth));
            p.drawText(QRectF(w-48,y,44,step),Qt::AlignVCenter|Qt::AlignRight,pct);
        }
    }
    void drawLine(QPainter& p,int w,int h)const{
        const QRectF plot(46,46,qMax(1,w-62),qMax(1,h-95));
        double low=0,high=0;for(const auto& g:groups){low=qMin(low,value(g));high=qMax(high,value(g));}
        if(low==high)high=1;
        const double scale=qMax(std::abs(low),std::abs(high)),lo=low/scale,hi=high/scale;
        auto yy=[&](double v){return plot.bottom()-plot.height()*(v/scale-lo)/(hi-lo);};
        p.setPen(QColor("#B8C5D6"));p.drawLine(QPointF(plot.left(),yy(0)),QPointF(plot.right(),yy(0)));
        p.setPen(QColor("#64748B"));const auto locale=QLocale(QLocale::Vietnamese);
        p.drawText(QRectF(0,plot.top()-7,43,16),Qt::AlignRight|Qt::AlignVCenter,locale.toString(high,'g',4));
        p.drawText(QRectF(0,plot.bottom()-7,43,16),Qt::AlignRight|Qt::AlignVCenter,locale.toString(low,'g',4));
        QPainterPath line;QVector<QPointF> points;
        const qreal step=plot.width()/qMax(1,int(groups.size()));
        for(int i=0;i<groups.size();++i){const QPointF point(plot.left()+step*(i+.5),yy(value(groups[i])));points.append(point);if(i==0)line.moveTo(point);else line.lineTo(point);}
        p.setPen(QPen(QColor("#287C92"),2));p.setBrush(Qt::NoBrush);p.drawPath(line);
        for(int i=0;i<points.size();++i){
            const auto point=points[i];p.setPen(Qt::NoPen);p.setBrush(QColor("#287C92"));p.drawEllipse(point,3,3);
            p.setPen(QColor("#24344C"));p.drawText(QRectF(point.x()-step/2,plot.bottom()+5,step,25),Qt::AlignHCenter|Qt::AlignTop,p.fontMetrics().elidedText(groups[i].label,Qt::ElideRight,qMax(1,int(step)-3)));
        }
    }
private:
    double value(const Group& g)const{switch(mode){case 0:return g.rows;case 2:return g.numeric?g.sum/g.numeric:0;case 3:return g.min;case 4:return g.max;default:return g.sum;}}
    QVector<Group> groups;int mode=0,kind=0;QString pieError;QVector<QPair<QString,double>> slices;
};
class DataPage final:public QWidget {
public:
    explicit DataPage(QWidget* parent=nullptr):QWidget(parent){
        setObjectName("DungDataPage");dung::creativeui::style(this);
        auto* root=new QVBoxLayout(this);root->setContentsMargins(14,12,14,12);root->setSpacing(8);
        auto* heading=new QLabel(QStringLiteral("Basic Data · Phân tích dữ liệu"),this);heading->setStyleSheet("font-size:21px;font-weight:700;");root->addWidget(heading);
        auto* top=new QHBoxLayout;
        auto* open=new QPushButton(QStringLiteral("Mở XLSX / CSV"),this);dung::creativeui::primary(open);top->addWidget(open);
        delimiter=new QComboBox(this);delimiter->addItem(QStringLiteral("Dấu phẩy (,)"),",");delimiter->addItem(QStringLiteral("Chấm phẩy (;)"),";");delimiter->addItem("Tab","\t");top->addWidget(delimiter);
        auto* sample=new QPushButton(QStringLiteral("Dữ liệu mẫu"),this);top->addWidget(sample);
        excelBtn=new QPushButton(QStringLiteral("Vùng Excel đang chọn"),this);excelBtn->hide();top->addWidget(excelBtn);top->addStretch();
        fileLabel=new QLabel(QStringLiteral("Chưa mở dữ liệu"),this);fileLabel->setTextFormat(Qt::PlainText);top->addWidget(fileLabel);root->addLayout(top);
        root->addWidget(dung::creativeui::section(QStringLiteral("PHÂN TÍCH & LỌC"),this));
        auto* filters=new QHBoxLayout;
        filters->addWidget(new QLabel(QStringLiteral("Nhóm theo"),this));group=new QComboBox(this);filters->addWidget(group,1);
        filters->addWidget(new QLabel(QStringLiteral("Chỉ tiêu"),this));number=new QComboBox(this);filters->addWidget(number,1);
        locale=new QComboBox(this);locale->addItem(QStringLiteral("Số kiểu Việt"));locale->addItem(QStringLiteral("Số kiểu Anh"));filters->addWidget(locale);
        metric=new QComboBox(this);metric->addItems({QStringLiteral("Biểu đồ: Tổng"),QStringLiteral("Số dòng"),QStringLiteral("Trung bình"),QStringLiteral("Nhỏ nhất"),QStringLiteral("Lớn nhất")});filters->addWidget(metric);
        filter=new QLineEdit(this);filter->setPlaceholderText(QStringLiteral("Lọc theo nội dung"));filters->addWidget(filter,1);root->addLayout(filters);
        auto* stats=new QHBoxLayout;
        for(auto** label:{&rowsLabel,&groupsLabel,&sumLabel,&skippedLabel}){
            *label=new QLabel(this);(*label)->setStyleSheet("background:#FFFFFF;border:1px solid #DFE6F0;border-radius:9px;padding:12px;color:#264F84;font-weight:700;");
            (*label)->setTextFormat(Qt::PlainText);stats->addWidget(*label,1);
        }
        root->addLayout(stats);
        warning=new QLabel(this);warning->setWordWrap(true);warning->setTextFormat(Qt::PlainText);root->addWidget(warning);
        auto* resultTabs=new QTabWidget(this);resultTabs->setObjectName("CreativeDataResults");
        auto* chartPage=new QWidget(resultTabs);auto* chartLayout=new QVBoxLayout(chartPage);chartLayout->setContentsMargins(8,8,8,8);
        auto* dashboardTools=new QHBoxLayout;
        dualChart=new QCheckBox(QStringLiteral("Hai biểu đồ"),this);dualChart->setChecked(true);dashboardTools->addWidget(dualChart);
        secondMetric=new QComboBox(this);secondMetric->setObjectName("DataSecondMetric");
        secondMetric->addItems({QStringLiteral("Biểu đồ 2: Số dòng"),QStringLiteral("Tổng"),QStringLiteral("Trung bình"),QStringLiteral("Nhỏ nhất"),QStringLiteral("Lớn nhất")});dashboardTools->addWidget(secondMetric);
        primaryType=new QComboBox(this);primaryType->setObjectName("DataPrimaryType");
        secondaryType=new QComboBox(this);secondaryType->setObjectName("DataSecondaryType");
        for(auto* type:{primaryType,secondaryType})type->addItems({QStringLiteral("Cột"),QStringLiteral("Tròn"),QStringLiteral("Đường")});
        dashboardTools->addWidget(new QLabel(QStringLiteral("Biểu đồ 1"),this));dashboardTools->addWidget(primaryType);
        dashboardTools->addWidget(new QLabel(QStringLiteral("Biểu đồ 2"),this));dashboardTools->addWidget(secondaryType);
        dashboardTools->addStretch();
        auto* saveConfig=new QPushButton(QStringLiteral("Lưu cấu hình"),this);dashboardTools->addWidget(saveConfig);
        auto* loadConfig=new QPushButton(QStringLiteral("Mở cấu hình"),this);dashboardTools->addWidget(loadConfig);
        chartLayout->addLayout(dashboardTools);
        connect(saveConfig,&QPushButton::clicked,this,[this]{
            auto path=QFileDialog::getSaveFileName(this,QStringLiteral("Lưu cấu hình phân tích"),{},QStringLiteral("Basic Data (*.dungdata)"));
            if(path.isEmpty())return;if(!path.endsWith(".dungdata",Qt::CaseInsensitive))path+=".dungdata";
            if(!saveConfiguration(path))QMessageBox::warning(this,QStringLiteral("Cấu hình"),QStringLiteral("Hãy mở dữ liệu trước và chọn tệp khác nguồn."));
        });
        connect(loadConfig,&QPushButton::clicked,this,[this]{
            auto path=QFileDialog::getOpenFileName(this,QStringLiteral("Mở cấu hình phân tích"),{},QStringLiteral("Basic Data (*.dungdata)"));
            if(path.isEmpty())return;
            if(!loadConfiguration(path))QMessageBox::warning(this,QStringLiteral("Cấu hình"),QStringLiteral("Cấu hình không hợp lệ hoặc tiêu đề cột không khớp. Hãy mở bảng dữ liệu tương ứng trước."));
        });
        dashboard=new QWidget(this);dashboard->setObjectName("DataDashboard");
        auto* charts=new QHBoxLayout(dashboard);charts->setContentsMargins(0,0,0,0);charts->setSpacing(8);
        chart=new Bars(dashboard);chart->setObjectName("DataPrimaryChart");charts->addWidget(chart,1);
        secondChart=new Bars(dashboard);secondChart->setObjectName("DataSecondaryChart");charts->addWidget(secondChart,1);
        chartLayout->addWidget(dashboard,1);resultTabs->addTab(chartPage,QStringLiteral("Biểu đồ"));
        model=new GroupModel(this);auto* table=new QTableView(this);
        auto* sorted=new QSortFilterProxyModel(this);sorted->setSourceModel(model);sorted->setSortRole(Qt::UserRole);
        sorted->setSortCaseSensitivity(Qt::CaseInsensitive);table->setModel(sorted);table->setAlternatingRowColors(true);
        table->setSortingEnabled(true);table->sortByColumn(-1,Qt::AscendingOrder);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);table->horizontalHeader()->setStretchLastSection(true);
        resultTabs->addTab(table,QStringLiteral("Bảng tổng hợp"));root->addWidget(resultTabs,1);
        auto* footer=new QHBoxLayout;auto* info=new QLabel(QStringLiteral("Chỉ đọc dữ liệu nguồn · Không chạy công thức trong CSV"),this);footer->addWidget(info);footer->addStretch();
        chartExport=new QPushButton(QStringLiteral("Xuất PNG"),this);footer->addWidget(chartExport);
        pdfExport=new QPushButton(QStringLiteral("Xuất PDF"),this);footer->addWidget(pdfExport);
        sendOffice=new QPushButton(QStringLiteral("Sang Office"),this);sendOffice->setObjectName("DataSendOffice");sendOffice->setToolTip(QStringLiteral("Chèn biểu đồ hiện tại vào tài liệu Office"));footer->addWidget(sendOffice);
        connect(sendOffice,&QPushButton::clicked,this,[this]{if(officeImageTarget)officeImageTarget(renderForOffice());});
        sendTable=new QPushButton(QStringLiteral("Bảng → Excel"),this);sendTable->setObjectName("DataSendTable");sendTable->setToolTip(QStringLiteral("Tạo bảng tính mới chứa bảng tổng hợp có thể chỉnh sửa"));footer->addWidget(sendTable);
        connect(sendTable,&QPushButton::clicked,this,[this]{if(officeTableTarget)officeTableTarget(summaryHtml());});
        exportBtn=new QPushButton(QStringLiteral("Xuất CSV"),this);dung::creativeui::primary(exportBtn);footer->addWidget(exportBtn);root->addLayout(footer);
        timer=new QTimer(this);timer->setSingleShot(true);timer->setInterval(180);
        connect(timer,&QTimer::timeout,this,[this]{refresh();});
        connect(filter,&QLineEdit::textChanged,this,[this]{timer->start();});
        for(auto* combo:{group,number,locale,metric,secondMetric,primaryType,secondaryType})connect(combo,&QComboBox::currentIndexChanged,this,[this]{refresh();});
        connect(dualChart,&QCheckBox::toggled,this,[this]{refresh();});
        connect(open,&QPushButton::clicked,this,[this]{
            const auto path=QFileDialog::getOpenFileName(this,QStringLiteral("Mở dữ liệu"),{},QStringLiteral("Bảng dữ liệu (*.xlsx *.csv *.tsv *.txt)"));if(!path.isEmpty())openFile(path);
        });
        connect(sample,&QPushButton::clicked,this,[this]{
            Table t;QString why;
            if(parseCsv(QStringLiteral("Kênh;Tháng;Doanh thu\nOnline;1;15000000\nCửa hàng;1;9000000\nOnline;2;18000000\nCửa hàng;2;11000000\nĐối tác;2;7000000\n"),';',&t,&why))setTable(std::move(t),QStringLiteral("Dữ liệu mẫu"));
        });
        connect(excelBtn,&QPushButton::clicked,this,[this]{
            if(!excelSelection)return;
            const auto text=excelSelection();Table t;QString why;
            if(!parseCsv(text,QLatin1Char('\t'),&t,&why)){QMessageBox::warning(this,QStringLiteral("Nhập vùng Excel"),why);return;}
            setTable(std::move(t),QStringLiteral("Vùng Excel · Dòng đầu là tiêu đề"));
        });
        connect(chartExport,&QPushButton::clicked,this,[this]{
            auto path=QFileDialog::getSaveFileName(this,QStringLiteral("Xuất biểu đồ"),{},QStringLiteral("PNG (*.png)"));if(path.isEmpty())return;
            if(!path.endsWith(".png",Qt::CaseInsensitive))path+=".png";
            if(!exportChart(path))QMessageBox::warning(this,QStringLiteral("Xuất biểu đồ"),QStringLiteral("Không ghi được ảnh biểu đồ."));
        });
        connect(pdfExport,&QPushButton::clicked,this,[this]{
            auto path=QFileDialog::getSaveFileName(this,QStringLiteral("Xuất báo cáo"),{},QStringLiteral("PDF (*.pdf)"));
            if(path.isEmpty())return;if(!path.endsWith(".pdf",Qt::CaseInsensitive))path+=".pdf";
            if(!exportReport(path))QMessageBox::warning(this,QStringLiteral("Xuất PDF"),QStringLiteral("Không xuất được báo cáo hoặc đường dẫn trùng tệp nguồn."));
        });
        connect(exportBtn,&QPushButton::clicked,this,[this]{
            timer->stop();refresh();
            auto path=QFileDialog::getSaveFileName(this,QStringLiteral("Xuất bảng tổng hợp"),{},QStringLiteral("CSV (*.csv)"));if(path.isEmpty())return;
            if(!path.endsWith(".csv",Qt::CaseInsensitive))path+=".csv";
            if(!exportSummary(path))QMessageBox::warning(this,QStringLiteral("Xuất CSV"),QStringLiteral("Không ghi được bảng tổng hợp hoặc đường dẫn trùng dữ liệu nguồn."));
        });
        refresh();
    }
    void setExcelSelection(std::function<QString()> fn){excelSelection=std::move(fn);excelBtn->setVisible(bool(excelSelection));}
    bool importWorksheet(const QString& path,const tbl::XlsxSheet& sheet,QString* why=nullptr){
        tbl::Table source;QString error;
        if(!tbl::readXlsxTable(path,sheet,source,error)){
            if(why)*why=error;return false;
        }
        if(source.rows.isEmpty()||source.header.size()>128||qint64(source.rows.size()+1)*source.header.size()>2000000){
            if(why)*why=QStringLiteral("Cần bảng có dữ liệu, tối đa 128 cột và 2 triệu ô.");return false;
        }
        Table t;t.headers=std::move(source.header);t.rows=std::move(source.rows);
        {QSignalBlocker block(locale);locale->setCurrentIndex(1);}
        setTable(std::move(t),QFileInfo(path).fileName()+QStringLiteral(" · ")+sheet.name);
        sourcePath=path;rawXlsx=true;refresh();return true;
    }
    bool openFile(const QString& path){
        if(path.endsWith(".xlsx",Qt::CaseInsensitive)){
            QList<tbl::XlsxSheet> sheets;QString why;
            if(!tbl::xlsxSheets(path,sheets,why)){QMessageBox::warning(this,QStringLiteral("Mở XLSX"),why);return false;}
            QStringList names;for(const auto& s:sheets)names.append(s.name);
            bool ok=true;QString selected=names.first();
            if(names.size()>1)selected=QInputDialog::getItem(this,QStringLiteral("Chọn worksheet"),QStringLiteral("Sheet dữ liệu (hàng 1 là tiêu đề)"),names,0,false,&ok);
            if(!ok)return false;
            if(!importWorksheet(path,sheets[names.indexOf(selected)],&why)){QMessageBox::warning(this,QStringLiteral("Mở XLSX"),why);return false;}
            return true;
        }
        Table t;QString why;const auto sep=path.endsWith(".tsv",Qt::CaseInsensitive)?QChar('\t'):delimiter->currentData().toString().at(0);
        if(!readCsv(path,sep,&t,&why)){QMessageBox::warning(this,QStringLiteral("Mở dữ liệu"),why);return false;}
        setTable(std::move(t),QFileInfo(path).fileName());sourcePath=path;return true;
    }
    void setTable(Table t,const QString& name){
        data=std::move(t);++dataRevision;sourcePath.clear();rawXlsx=false;fileLabel->setText(name);
        {QSignalBlocker a(group),b(number),c(filter);group->clear();number->clear();filter->clear();
            number->addItem(QStringLiteral("Đếm số dòng"),-1);
            for(int i=0;i<data.headers.size();++i){
                const QString title=data.headers[i].isEmpty()?QStringLiteral("Cột %1").arg(i+1):data.headers[i];
                group->addItem(title,i);number->addItem(title,i);
            }
            if(data.headers.size()>1)number->setCurrentIndex(data.headers.size());
        }
        refresh();
    }
    bool exportSummary(const QString& path){
        timer->stop();refresh();
        if(!model->summary.ok||path.isEmpty())return false;
        if(!sourcePath.isEmpty()){
            QFileInfo source(sourcePath),dest(path);
            if(!source.canonicalFilePath().isEmpty()&&source.canonicalFilePath()==dest.canonicalFilePath())return false;
            if(source.absoluteFilePath().compare(dest.absoluteFilePath(),Qt::CaseInsensitive)==0)return false;
        }
        QSaveFile f(path);f.setDirectWriteFallback(false);if(!f.open(QIODevice::WriteOnly))return false;
        auto field=[](QString s){ // Treat spreadsheet formula prefixes as literal text.
            const auto trimmed=s.trimmed();
            if(!trimmed.isEmpty()&&QStringLiteral("=+-@").contains(trimmed.front()))s.prepend(QChar(0x0027));
            s.replace(QStringLiteral("\""),QStringLiteral("\"\""));return QStringLiteral("\"")+s+QStringLiteral("\"");
        };
        QByteArray header=QByteArray::fromHex("efbbbf")+QStringLiteral("Nhóm,Số dòng,Số hợp lệ,Tổng,Trung bình,Nhỏ nhất,Lớn nhất\r\n").toUtf8();
        if(f.write(header)!=header.size())return false;
        for(const auto& g:model->summary.groups){
            QStringList cells{field(g.label),QString::number(g.rows),QString::number(g.numeric)};
            for(double v:{g.sum,g.numeric?g.sum/g.numeric:0.,g.min,g.max})cells.append(g.numeric?QString::number(v,'g',15):QString());
            const auto line=(cells.join(',')+"\r\n").toUtf8();if(f.write(line)!=line.size())return false;
        }
        return f.commit();
    }
    QString summaryHtml(){
        timer->stop();refresh();if(!model->summary.ok)return {};
        // HTML cells are escaped; formula-like group labels are prefixed with
        // an apostrophe rather than passed as executable spreadsheet input.
        QString result=QStringLiteral("<html><body><table border=\"1\"><tr>");
        for(int i=0;i<7;++i)result+=QStringLiteral("<th>")+model->headerData(i,Qt::Horizontal,Qt::DisplayRole).toString().toHtmlEscaped()+QStringLiteral("</th>");
        result+=QStringLiteral("</tr>");
        for(const auto& g:model->summary.groups){
            QString label=g.label.simplified();
            if(!label.isEmpty()&&QStringLiteral("=+-@").contains(label.front()))label.prepend(QChar(0x27));
            result+=QStringLiteral("<tr><td>")+label.toHtmlEscaped()+QStringLiteral("</td><td>")+QString::number(g.rows)+QStringLiteral("</td><td>")+QString::number(g.numeric)+QStringLiteral("</td>");
            for(double v:{g.sum,g.numeric?g.sum/g.numeric:0.,g.min,g.max})
                result+=QStringLiteral("<td>")+(g.numeric?QString::number(v,'g',15):QString())+QStringLiteral("</td>");
            result+=QStringLiteral("</tr>");
            if(result.size()>8*1024*1024)return {};
        }
        return result+QStringLiteral("</table></body></html>");
    }
    void setOfficeTableTarget(std::function<void(const QString&)> target){officeTableTarget=std::move(target);refresh();}
    QImage renderForOffice(){
        timer->stop();refresh();
        if(!model->summary.ok||model->summary.groups.isEmpty())return {};
        QImage output(1600,dualChart->isChecked()?500:896,QImage::Format_ARGB32_Premultiplied);
        if(output.isNull())return {};
        output.fill(Qt::white);QPainter p(&output);
        if(dualChart->isChecked()){chart->paintChart(p,QRectF(0,0,792,500));secondChart->paintChart(p,QRectF(808,0,792,500));}
        else chart->paintChart(p,QRectF(0,0,1600,896));
        p.end();return output;
    }
    void setOfficeImageTarget(std::function<void(const QImage&)> target){officeImageTarget=std::move(target);refresh();}
    bool exportChart(const QString& path){
        timer->stop();refresh();if(!model->summary.ok||model->summary.groups.isEmpty()||path.isEmpty())return false;
        if(!sourcePath.isEmpty()&&(QFileInfo(sourcePath).absoluteFilePath().compare(QFileInfo(path).absoluteFilePath(),Qt::CaseInsensitive)==0||
           (!QFileInfo(sourcePath).canonicalFilePath().isEmpty()&&QFileInfo(sourcePath).canonicalFilePath()==QFileInfo(path).canonicalFilePath())))return false;
        QSaveFile f(path);f.setDirectWriteFallback(false);return f.open(QIODevice::WriteOnly)&&dashboard->grab().save(&f,"PNG")&&f.commit();
    }
    bool exportReport(const QString& path){
        timer->stop();refresh();
        if(path.isEmpty()||!model->summary.ok)return false;
        const QFileInfo dest(path),input(sourcePath);
        if(!sourcePath.isEmpty()&&(input.absoluteFilePath().compare(dest.absoluteFilePath(),Qt::CaseInsensitive)==0||
           (!input.canonicalFilePath().isEmpty()&&input.canonicalFilePath()==dest.canonicalFilePath())))return false;
        QSaveFile file(path);file.setDirectWriteFallback(false);if(!file.open(QIODevice::WriteOnly))return false;
        {
            QPdfWriter pdf(&file);pdf.setTitle(QStringLiteral("Basic Data — Báo cáo phân tích"));pdf.setCreator(QStringLiteral("Dũng Office"));pdf.setResolution(96);
            if(!pdf.setPageLayout(QPageLayout(QPageSize(QPageSize::A4),QPageLayout::Landscape,QMarginsF(10,10,10,10))))return false;
            QPainter p(&pdf);if(!p.isActive())return false;
            const int w=pdf.width(),h=pdf.height();int pageNo=1,y=0;
            const QLocale vi(QLocale::Vietnamese);
            const auto& summary=model->summary;
            auto line=[&](const QString& text,int size,int height,bool bold=false){
                QFont f=font();f.setPixelSize(size);f.setBold(bold);p.setFont(f);p.setPen(QColor("#24344C"));
                p.drawText(QRect(0,y,w,height),Qt::AlignVCenter,p.fontMetrics().elidedText(text.simplified(),Qt::ElideRight,w-2));y+=height;
            };
            auto footer=[&]{
                QFont f=font();f.setPixelSize(11);p.setFont(f);p.setPen(QColor("#64748B"));
                p.drawLine(0,h-24,w,h-24);p.drawText(QRect(0,h-22,w,20),Qt::AlignVCenter|Qt::AlignRight,QStringLiteral("Basic Data · Trang %1").arg(pageNo));
            };
            auto header=[&](bool first){
                y=0;line(first?QStringLiteral("BÁO CÁO PHÂN TÍCH DỮ LIỆU"):QStringLiteral("BẢNG TỔNG HỢP · TIẾP THEO"),22,32,true);
                line(QStringLiteral("Nguồn: %1").arg(fileLabel->text()),13,22);
                line(QStringLiteral("Nhóm: %1 · Chỉ tiêu: %2").arg(group->currentText(),number->currentText()),13,20);
                line(QStringLiteral("Bộ lọc: %1").arg(filter->text().trimmed().isEmpty()?QStringLiteral("Tất cả"):filter->text()),12,20);
                y+=6;
            };
            header(true);
            line(QStringLiteral("%1 dòng · %2 nhóm · %3 · Bỏ qua %4 ô").arg(summary.rows).arg(summary.groups.size()).arg(sumLabel->text()).arg(summary.skipped),15,30,true);
            if(rawXlsx)line(QStringLiteral("XLSX: dùng giá trị lưu trong ô, không tính lại công thức hoặc định dạng ngày/tiền tệ."),11,18);
            if(summary.skipped)line(QStringLiteral("Ô không phải số, rỗng hoặc mơ hồ không được tính vào chỉ tiêu số."),11,18);
            const int chartHeight=240;
            if(dualChart->isChecked()){
                chart->paintChart(p,QRectF(0,y,(w-12)/2.,chartHeight));secondChart->paintChart(p,QRectF((w+12)/2.,y,(w-12)/2.,chartHeight));
            }else chart->paintChart(p,QRectF(0,y,w,chartHeight));
            y+=chartHeight+12;
            const double fractions[]={.24,.095,.095,.145,.145,.14,.14};
            const int rowHeight=23;
            auto row=[&](const QStringList& cells,bool headings,int index){
                p.fillRect(QRect(0,y,w,rowHeight),headings?QColor("#315B79"):index%2?QColor("#F1F5F9"):QColor("#FFFFFF"));
                QFont f=font();f.setPixelSize(12);f.setBold(headings);p.setFont(f);p.setPen(headings?Qt::white:QColor("#24344C"));
                double x=0;for(int i=0;i<7;++i){
                    const int left=qRound(x*w),right=qRound((x+fractions[i])*w);x+=fractions[i];
                    const auto text=p.fontMetrics().elidedText(cells.value(i).simplified(),Qt::ElideRight,qMax(1,right-left-12));
                    p.drawText(QRect(left+6,y,right-left-12,rowHeight),Qt::AlignVCenter|(i==0?Qt::AlignLeft:Qt::AlignRight),text);
                }y+=rowHeight;
            };
            QStringList headings;for(int i=0;i<7;++i)headings.append(model->headerData(i,Qt::Horizontal,Qt::DisplayRole).toString());
            row(headings,true,0);
            // Include every filtered group; PDF labels may be shortened to fit,
            // CSV remains the full precision and full label export.
            for(int i=0;i<model->rowCount();++i){
                if(y+rowHeight>h-35){footer();if(!pdf.newPage()){p.end();return false;}++pageNo;header(false);row(headings,true,0);}
                QStringList values;for(int col=0;col<7;++col)values.append(model->data(model->index(i,col),Qt::DisplayRole).toString());
                row(values,false,i);
            }
            footer();if(!p.end())return false;
        }
        return file.commit();
    }
    bool saveConfiguration(const QString& path){
        if(data.headers.isEmpty()||path.isEmpty()||filter->text().size()>4096)return false;
        if(!sourcePath.isEmpty()&&(QFileInfo(sourcePath).absoluteFilePath().compare(QFileInfo(path).absoluteFilePath(),Qt::CaseInsensitive)==0||
            (!QFileInfo(sourcePath).canonicalFilePath().isEmpty()&&QFileInfo(sourcePath).canonicalFilePath()==QFileInfo(path).canonicalFilePath())))return false;
        QJsonArray headers;for(const auto& h:data.headers)headers.append(h);
        const auto bytes=QJsonDocument(QJsonObject{{"format","dung-data"},{"version",2},{"headers",headers},
            {"group",group->currentIndex()},{"number",number->currentIndex()},{"locale",locale->currentIndex()},
            {"metric",metric->currentIndex()},{"secondMetric",secondMetric->currentIndex()},{"dual",dualChart->isChecked()},{"filter",filter->text()},{"primaryType",primaryType->currentIndex()},{"secondaryType",secondaryType->currentIndex()}}).toJson(QJsonDocument::Compact);
        if(bytes.size()>1024*1024)return false;
        QSaveFile f(path);f.setDirectWriteFallback(false);return f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size()&&f.commit();
    }
    bool loadConfiguration(const QString& path){
        QFile f(path);if(data.headers.isEmpty()||!f.open(QIODevice::ReadOnly)||f.size()>1024*1024)return false;
        QJsonParseError error;const auto json=QJsonDocument::fromJson(f.readAll(),&error);
        if(error.error!=QJsonParseError::NoError||!json.isObject())return false;
        const auto o=json.object();const int version=o.value("version").toInt();if(o.value("format").toString()!="dung-data"||(version!=1&&version!=2)||!o.value("headers").isArray())return false;
        const auto headers=o.value("headers").toArray();if(headers.size()!=data.headers.size())return false;
        for(qsizetype i=0;i<headers.size();++i)if(!headers[i].isString()||headers[i].toString()!=data.headers[i])return false;
        auto index=[&](const char* key,QComboBox* box){const int n=o.value(key).toInt(-1);return n>=0&&n<box->count()?n:-1;};
        const int g=index("group",group),n=index("number",number),l=index("locale",locale),m=index("metric",metric),s=index("secondMetric",secondMetric);
        const int pt=version==1?0:index("primaryType",primaryType),st=version==1?0:index("secondaryType",secondaryType);
        if(pt<0||st<0||g<0||n<0||l<0||m<0||s<0||!o.value("dual").isBool()||!o.value("filter").isString()||o.value("filter").toString().size()>4096)return false;
        timer->stop();
        {QSignalBlocker a(group),b(number),c(locale),d(metric),e(secondMetric),v(dualChart),q(filter),p(primaryType),r(secondaryType);
            group->setCurrentIndex(g);number->setCurrentIndex(n);locale->setCurrentIndex(l);metric->setCurrentIndex(m);
            primaryType->setCurrentIndex(pt);secondaryType->setCurrentIndex(st);
            secondMetric->setCurrentIndex(s);dualChart->setChecked(o.value("dual").toBool());filter->setText(o.value("filter").toString());
        }
        refresh();return true;
    }
    const Summary& summary()const{return model->summary;}
private:
    void refresh(){
        const int labelCol=group->currentIndex(),num=number->currentIndex()<0?-1:number->currentData().toInt();
        const bool vi=locale->currentIndex()==0;const auto query=filter->text().trimmed();
        const bool changed=lastRevision!=dataRevision||lastGroup!=labelCol||lastNumber!=num||lastVi!=vi||lastQuery!=query;
        if(changed){
            QElapsedTimer elapsed;elapsed.start();auto next=summarize(data,labelCol,num,vi,query);
            model->setSummary(std::move(next));
            lastRevision=dataRevision;lastGroup=labelCol;lastNumber=num;lastVi=vi;lastQuery=query;
            ++aggregationRuns;setProperty("aggregationRuns",aggregationRuns);setProperty("aggregationMs",elapsed.elapsed());
        }
        const auto& s=model->summary;
        rowsLabel->setText(QStringLiteral("Dòng: %1").arg(s.rows));
        groupsLabel->setText(QStringLiteral("Nhóm: %1").arg(s.groups.size()));
        sumLabel->setText(num<0?QStringLiteral("Chỉ tiêu: Đếm"):QStringLiteral("Tổng: %1").arg(QLocale(QLocale::Vietnamese).toString(s.sum,'g',12)));
        skippedLabel->setText(QStringLiteral("Bỏ qua: %1").arg(s.skipped));
        QString message=!s.ok&&!data.rows.isEmpty()?QStringLiteral("Không thể tổng hợp: dữ liệu không đều hoặc quá 10.000 nhóm."):
            s.skipped?QStringLiteral("Bỏ qua %1 ô trống, không phải số hoặc số mơ hồ. Chọn đúng kiểu số Việt/Anh và kiểm tra dữ liệu.").arg(s.skipped):QString();
        if(rawXlsx)message+=QStringLiteral(" · XLSX: đọc giá trị lưu trong ô, không áp dụng định dạng ngày/tiền tệ hoặc tính công thức. Số mơ hồ vẫn bị bỏ qua.");
        warning->setText(message);
        const int m=metric->currentIndex();chart->setSummary(s,num<0||m==1?0:m==0?1:m,primaryType->currentIndex());
        secondChart->setSummary(s,num<0?0:secondMetric->currentIndex(),secondaryType->currentIndex());
        secondaryType->setEnabled(dualChart->isChecked());
        secondChart->setVisible(dualChart->isChecked());secondMetric->setEnabled(dualChart->isChecked()&&num>=0);
        chartExport->setEnabled(s.ok&&!s.groups.isEmpty());exportBtn->setEnabled(s.ok);pdfExport->setEnabled(s.ok);sendOffice->setEnabled(s.ok&&!s.groups.isEmpty()&&bool(officeImageTarget));sendTable->setEnabled(s.ok&&bool(officeTableTarget));
    }
    bool rawXlsx=false;
    quint64 dataRevision=0,lastRevision=~quint64(0),aggregationRuns=0;
    int lastGroup=-2,lastNumber=-2;bool lastVi=true;QString lastQuery;
    Table data;QString sourcePath;GroupModel* model=nullptr;Bars* chart=nullptr,*secondChart=nullptr;
    QWidget* dashboard=nullptr;QCheckBox* dualChart=nullptr;QComboBox* secondMetric=nullptr,*primaryType=nullptr,*secondaryType=nullptr;
    QComboBox* delimiter=nullptr,*group=nullptr,*number=nullptr,*locale=nullptr,*metric=nullptr;
    QLineEdit* filter=nullptr;QTimer* timer=nullptr;QLabel* fileLabel=nullptr,*rowsLabel=nullptr,*groupsLabel=nullptr,*sumLabel=nullptr,*skippedLabel=nullptr,*warning=nullptr;
    QPushButton* exportBtn=nullptr,*excelBtn=nullptr,*chartExport=nullptr,*pdfExport=nullptr;
    std::function<QString()> excelSelection;
    std::function<void(const QImage&)> officeImageTarget;std::function<void(const QString&)> officeTableTarget;QPushButton* sendOffice=nullptr,*sendTable=nullptr;
};
}
