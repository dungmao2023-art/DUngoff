// SPDX-License-Identifier: MPL-2.0
#include "../../app/src/data/DataPage.h"
#include <QApplication>
#include <QTemporaryDir>
#include <QDebug>
using namespace dung::data;
int main(int argc,char** argv){
    QApplication app(argc,argv);
    int fail=0;
    auto check=[&](bool ok,const char* name){qInfo()<<(ok?"PASS":"FAIL")<<name;if(!ok)++fail;};
    Table t;QString why;
    check(parseCsv(QStringLiteral("Kênh;Doanh thu\r\nOnline;100\r\nOnline;200\r\nCửa hàng;-50\r\nCửa hàng;1.234\r\n"),';',&t,&why),"parse Vietnamese UTF-8 delimited table");
    auto s=summarize(t,0,1,true);
    check(s.ok&&s.rows==4&&s.groups.size()==2&&s.numeric==3&&s.skipped==1&&s.sum==250,"aggregate with ambiguous number excluded");
    check(s.groups.size()==2&&s.groups[0].sum==300&&s.groups[0].min==100&&s.groups[0].max==200&&s.groups[1].sum==-50,"exact grouped totals including negative values");
    s=summarize(t,0,-1,true,"Online");
    check(s.ok&&s.rows==2&&s.groups.size()==1&&s.groups[0].rows==2,"filtered row counts");
    Table quoted;
    check(parseCsv(QStringLiteral("A,B\r\n\"multi\nline\",\"say \"\"hi\"\"\"\r\n"),',',&quoted,&why)&&quoted.rows.size()==1&&quoted.rows[0][0]=="multi\nline"&&quoted.rows[0][1]=="say \"hi\"","quoted embedded newline and escaped quote");
    check(!parseCsv("A,B\n1,2,3",',',&quoted,&why),"reject irregular column count");
    check(!parseCsv("A,B\n\"unclosed,2",',',&quoted,&why),"reject malformed quoted input");
    check(parseCsv("A\tB\n001\t10\n", '\t',&quoted,&why)&&quoted.rows[0][0]=="001","TSV preserves leading zeros");
    DataPage page;page.resize(1100,760);page.show();app.processEvents();
    page.setTable(t,"QA");
    check(page.summary().ok&&page.summary().sum==250,"actual dashboard default grouping");
    auto* table=page.findChild<QTableView*>();
    check(table&&table->model()->rowCount()==2&&table->model()->columnCount()==7,"virtualized grouped view");
    const auto aggregationBefore=page.property("aggregationRuns").toULongLong();
    for(auto* combo:page.findChildren<QComboBox*>())if(combo->itemText(0)==QStringLiteral("Biểu đồ: Tổng"))combo->setCurrentIndex(2);
    check(page.property("aggregationRuns").toULongLong()==aggregationBefore,"chart metric changes reuse aggregation");
    if(table){table->sortByColumn(3,Qt::DescendingOrder);app.processEvents();}
    check(table&&table->model()->index(0,3).data(Qt::UserRole).toDouble()==300,"sort grouped table by numeric total");
    auto* filter=page.findChild<QLineEdit*>();if(filter)filter->setText("Online");
    QTemporaryDir dir;const auto result=dir.filePath("summary.csv");
    check(page.exportSummary(result)&&page.summary().rows==2,"export flushes pending filter");
    QFile f(result);
    check(f.open(QIODevice::ReadOnly)&&f.readAll().contains("Online,")==false,"summary labels quoted");
    f.close();Table roundtrip;
    check(readCsv(result,',',&roundtrip,&why)&&roundtrip.rows.size()==1&&roundtrip.rows[0][0]=="Online"&&roundtrip.rows[0][3]=="300","summary export has exact filtered values");
    Table injection;
    check(parseCsv("Name,Value\n=1+1,20",',',&injection,&why),"read formula-looking text without execution");
    page.setTable(injection,"QA");
    const auto safe=dir.filePath("safe.csv");
    check(page.exportSummary(safe)&&readCsv(safe,',',&roundtrip,&why)&&roundtrip.rows[0][0]=="'=1+1","CSV export escapes formula-like labels");
    check(!page.grab().isNull(),"dashboard paints real table and chart");
    const auto chartPath=dir.filePath("chart.png");
    check(page.exportChart(chartPath)&&!QImage(chartPath).isNull(),"export real chart as PNG");
    if(argc>1){
        const QString workbook=QString::fromLocal8Bit(argv[1]);
        QList<tbl::XlsxSheet> sheets;
        check(tbl::xlsxSheets(workbook,sheets,why)&&sheets.size()==2,"catalog real XLSX worksheet parts");
        if(sheets.size()==2){
            check(page.importWorksheet(workbook,sheets[0],&why)&&page.summary().ok&&
                page.summary().rows==3&&page.summary().sum==275.5,"read XLSX directly and aggregate exact stored values");
            check(!page.importWorksheet(workbook,sheets[1],&why)&&page.summary().sum==275.5,
                "reject formulas without discarding current dashboard");
            check(!page.exportSummary(workbook),"protect imported XLSX source file");
        }
    }else check(false,"XLSX fixture argument required");
    page.setTable(t,QStringLiteral("Preset fixture"));
    auto* second=page.findChild<QComboBox*>("DataSecondMetric");
    auto* secondary=page.findChild<QWidget*>("DataSecondaryChart");
    auto* dashboard=page.findChild<QWidget*>("DataDashboard");
    check(second&&secondary&&dashboard&&secondary->isVisible(),"dual dashboard visible");
    const auto beforeSecond=page.property("aggregationRuns").toULongLong();
    if(second)second->setCurrentIndex(3);
    check(page.property("aggregationRuns").toULongLong()==beforeSecond,"second chart uses cached aggregation");
    if(filter)filter->setText("Online");
    const auto preset=dir.filePath("report.dungdata");
    check(page.saveConfiguration(preset),"save dashboard preset");
    if(filter)filter->clear();if(second)second->setCurrentIndex(0);
    check(page.loadConfiguration(preset)&&page.summary().rows==2&&second&&second->currentIndex()==3,"restore filter and secondary metric from preset");
    const auto combined=dir.filePath("dashboard.png");
    check(page.exportChart(combined)&&dashboard&&QImage(combined).width()>=dashboard->width(),"export combined dashboard");
    page.setTable(injection,"Different schema");
    check(!page.loadConfiguration(preset)&&page.summary().rows==1,"reject incompatible preset without replacing current data");
    page.setTable(t,QStringLiteral("Báo cáo tiếng Việt"));
    if(filter)filter->setText("Online");
    const auto report=dir.filePath("filtered.pdf");
    check(page.exportReport(report)&&page.summary().rows==2&&page.summary().sum==300,"PDF report flushes pending filter and uses exact totals");
    QFile reportFile(report);
    check(reportFile.open(QIODevice::ReadOnly)&&reportFile.read(5)=="%PDF-","actual PDF file signature");
    reportFile.close();
    const auto pdfCached=page.property("aggregationRuns").toULongLong();
    check(page.exportReport(report)&&page.property("aggregationRuns").toULongLong()==pdfCached,"PDF export reuses cached summary");
    Table large;large.headers={QStringLiteral("Nhóm"),QStringLiteral("Giá trị")};
    for(int i=0;i<100;++i)large.rows.append(QStringList{QStringLiteral("Nhóm %1").arg(i),QString::number(i+1)});
    page.setTable(large,QStringLiteral("Báo cáo nhiều trang"));
    const auto multi=dir.filePath("multipage.pdf");
    check(page.exportReport(multi)&&page.summary().groups.size()==100,"export every group in multipage PDF report");
    QFile multiFile(multi);
    if(multiFile.open(QIODevice::ReadOnly)){
        const auto bytes=multiFile.readAll();
        check(bytes.startsWith("%PDF-")&&bytes.count("/Type /Page")>=4,"PDF has multiple physical pages");
    }else check(false,"multipage PDF readable");
    if(argc>1){
        const QString workbook=QString::fromLocal8Bit(argv[1]);QList<tbl::XlsxSheet> sheets;
        if(tbl::xlsxSheets(workbook,sheets,why)&&!sheets.isEmpty()&&page.importWorksheet(workbook,sheets[0],&why))
            check(!page.exportReport(workbook),"PDF report cannot overwrite imported XLSX");
        else check(false,"PDF source protection fixture");
    }
    page.setTable(t,"Chart modes");
    auto* primaryType=page.findChild<QComboBox*>("DataPrimaryType");
    auto* secondaryType=page.findChild<QComboBox*>("DataSecondaryType");
    auto* primaryChart=page.findChild<QWidget*>("DataPrimaryChart");
    check(primaryType&&secondaryType&&primaryChart,"independent chart type controls");
    if(primaryType&&secondaryType&&primaryChart){
        // Default sum includes a negative group, so a pie would be misleading.
        for(auto* box:page.findChildren<QComboBox*>())if(box->itemText(0)==QStringLiteral("Biểu đồ: Tổng"))box->setCurrentIndex(0);
        const auto beforeTypes=page.property("aggregationRuns").toULongLong();
        primaryType->setCurrentIndex(1);secondaryType->setCurrentIndex(2);
        check(!primaryChart->property("pieError").toString().isEmpty(),"pie rejects negative totals");
        check(page.property("aggregationRuns").toULongLong()==beforeTypes,"chart type changes reuse aggregation");
        if(filter)filter->setText("Online");
        const auto modesPdf=dir.filePath("chart-modes.pdf");
        check(page.exportReport(modesPdf)&&primaryChart->property("pieError").toString().isEmpty()&&primaryChart->property("pieSlices").toInt()==1,"valid filtered pie and line PDF");
        const auto chartPreset=dir.filePath("chart-types.dungdata");
        check(page.saveConfiguration(chartPreset),"save chart type preset");
        primaryType->setCurrentIndex(0);secondaryType->setCurrentIndex(0);
        check(page.loadConfiguration(chartPreset)&&primaryType->currentIndex()==1&&secondaryType->currentIndex()==2,"restore independent chart types");
        Table many;many.headers={"Group","Value"};
        for(int i=0;i<15;++i)many.rows.append(QStringList{QString::number(i),QString::number(i+1)});
        page.setTable(many,"All groups");
        check(primaryChart->property("pieSlices").toInt()==10&&primaryChart->property("pieError").toString().isEmpty(),"pie includes remaining groups as tenth slice");
        check(!primaryChart->grab().isNull(),"pie chart paints");
    }
    page.setTable(t,"Excel summary");
    if(filter)filter->setText("Online");
    QString transferredTable;page.setOfficeTableTarget([&](const QString& html){transferredTable=html;});
    auto* tableTransfer=page.findChild<QPushButton*>("DataSendTable");
    if(tableTransfer)tableTransfer->click();
    check(transferredTable.contains("<td>Online</td>")&&transferredTable.contains("<td>300</td>")&&!transferredTable.contains("Cửa hàng"),"Excel transfer includes filtered exact summary");
    Table dangerous;dangerous.headers={"Name","Value"};dangerous.rows={{"=1+1", "20"},{"<img src=x>", "3"}};
    page.setTable(dangerous,"Excel safety");
    const auto safeTable=page.summaryHtml();
    check(safeTable.contains("<td>'=1+1</td>")&&safeTable.contains("&lt;img src=x&gt;")&&!safeTable.contains("<img"),"Excel table escapes HTML and formula-like labels");
    return fail?1:0;
}
