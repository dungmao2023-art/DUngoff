// SPDX-License-Identifier: MPL-2.0
#include "../../app/src/excel/NativeGrid.h"
#include "../../app/src/excel/NativeGridBatch.h"
#include "../../app/src/excel/NativeCellSave.h"
#include "../../app/src/excel/NativeGridDialog.h"
#include <QApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QTemporaryDir>
using namespace dung::excel;
int main(int argc,char** argv){
    if(qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))qputenv("QT_QPA_PLATFORM","offscreen");
    QApplication app(argc,argv);
    if(argc!=2)return 2;
    int failed=0;
    auto check=[&](bool ok,const char* what){qInfo()<<(ok?"PASS":"FAIL")<<what;if(!ok)++failed;};
    int r=0,c=0;
    check(parseAddress("XFD1048576",&r,&c)&&r==1048575&&c==16383,"Excel coordinate limits");
    check(!parseAddress("XFE1",&r,&c)&&!parseAddress("A1048577",&r,&c)&&!parseAddress("A01",&r,&c),"Reject out-of-range and invalid addresses");
    check(dung::ooxml::resolvePart("xl/workbook.xml","worksheets/sheet2.xml")=="xl/worksheets/sheet2.xml"&&
        dung::ooxml::resolvePart("xl/workbook.xml","../../outside").isEmpty()&&
        dung::ooxml::resolvePart("xl/workbook.xml","https://example.org").isEmpty(),"Internal relationship paths only");
    const auto path=app.arguments().at(1);
    const auto hash=dung::ooxml::fingerprint(path);
    NativeWorkbook workbook;QString error;QElapsedTimer clock;clock.start();
    if(!workbook.open(path,&error)){qCritical()<<error;return 1;}
    qInfo()<<"Workbook catalog ms"<<clock.elapsed();
    check(workbook.sheets().size()==2&&workbook.sheets()[0].name==QStringLiteral("Dữ liệu")&&
          workbook.sheets()[1].hidden,"Ordered worksheets and hidden state");
    NativeSheetData data;clock.restart();
    if(!workbook.readSheet(0,&data,&error)){qCritical()<<error;return 1;}
    qInfo()<<"Sparse worksheet ms"<<clock.elapsed()<<"stored cells"<<data.cells.size();
    check(data.rows==maxRows&&data.columns==maxColumns&&data.cells.size()==4,"Sparse sheet does not allocate empty grid cells");
    check(data.defaultRowPoints==18&&data.defaultColumnChars==12&&data.rowPoints.value(0)==24&&
          data.columnChars.value(0)==20&&data.columnChars.value(1)==20&&data.hiddenColumns.contains(2),
          "Read native worksheet geometry without dense row allocation");
    const auto* a=data.cell(0,0);const auto* b=data.cell(0,1);const auto* cc=data.cell(0,2);
    check(a&&a->value==QStringLiteral("Tiếng Việt"),"Shared rich text and Vietnamese");
    check(b&&b->formula=="1+2"&&b->value=="3"&&b->style==2,"Preserve formula and cached result separately");
    check(cc&&cc->value==QStringLiteral("Xin chào"),"Inline text");
    const auto* far=data.cell(maxRows-1,maxColumns-1);
    check(far&&far->value=="42"&&!data.cell(500000,300),"Far cell and empty cell lookup");
    const QByteArray xml=R"(<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><sheetData><row r="1"><c r="A1" s="2"><v>42</v></c><c r="B1" t="inlineStr"><is><t>hello</t></is></c></row></sheetData></worksheet>)";
    QByteArray patched;
    QByteArray expected=xml;expected.replace("<v>42</v>","<v>123.5</v>");
    check(patchPlainCell(xml,0,0,"123.5",&patched,&error)&&patched==expected,"Native numeric patch preserves every other XML byte");
    expected=xml;expected.replace("<t>hello</t>","<t>A &amp; B</t>");
    check(patchPlainCell(xml,0,1,"A & B",&patched,&error)&&patched==expected,"Native text patch escapes markup and preserves sheet structure");
    check(!patchPlainCell(xml,0,0,"=SUM(A2)",&patched,&error)&&!patchPlainCell(xml,3,4,"5",&patched,&error),"Reject formulas and absent cells");
    QByteArray formulaXml=xml;formulaXml.replace("<v>42</v>","<f>1+2</f><v>3</v>");
    check(!plainWorksheetForSave(formulaXml,&error)&&!patchPlainCell(formulaXml,0,0,"4",&patched,&error),
          "Reject formula edits and dependency-bearing worksheet saves");
    QString scalarType;
    check(scalarInput("123456789012345",&scalarType)&&scalarType=="n"&&
          scalarInput("1.23456789012345e20",&scalarType)&&scalarType=="n"&&
          scalarInput("0.00000123456789012345",&scalarType)&&scalarType=="n",
          "Keep valid 15-digit numbers and scientific notation numeric");
    check(scalarInput("1234567890123456",&scalarType)&&scalarType=="inlineStr"&&
          scalarInput("9007199254740993",&scalarType)&&scalarType=="inlineStr"&&
          scalarInput("1.234567890123456",&scalarType)&&scalarType=="inlineStr"&&
          scalarInput("1000000000000000",&scalarType)&&scalarType=="inlineStr",
          "Preserve long integer identifiers and overprecision decimals as text");
    const QByteArray beforePrecision=patched;
    check(!patchPlainCell(xml,0,0,"9007199254740993",&patched,&error)&&patched==beforePrecision,
          "Refuse precision loss in type-preserving numeric edit");
    const QByteArray sparse=R"(<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><dimension ref="A1:D1"/><sheetData><row r="1"><c r="A1" s="2"><v>42</v></c><c r="C1" t="inlineStr"><is><t>hello</t></is></c><c r="D1" s="3"/></row></sheetData></worksheet>)";
    check(patchScalarCell(sparse,0,0,"Mã 001",&patched,&error)&&
          patched.contains("r=\"A1\" s=\"2\" t=\"inlineStr\"")&&patched.contains("Mã 001"),
          "Scalar conversion retains original cell style");
    check(patchScalarCell(sparse,0,1,"001",&patched,&error)&&
          patched.contains("r=\"B1\" t=\"inlineStr\"")&&patched.indexOf("r=\"B1\"")<patched.indexOf("r=\"C1\""),
          "Missing cell inserted in address order; leading zero identifier stays text");
    check(patchScalarCell(sparse,0,3,"123",&patched,&error)&&
          patched.contains("<c r=\"D1\" s=\"3\"><v>123</v></c>"),
          "Existing empty styled cell becomes numeric");
    check(patchScalarCell(sparse,0,4,"7",&patched,&error)&&
          patched.contains("ref=\"A1:E1\"")&&patched.contains("<c r=\"E1\"><v>7</v></c>"),
          "Expand dimension for a new column");
    check(patchScalarCell(sparse,1,0,"7",&patched,&error)&&
          patched.contains("ref=\"A1:D2\"")&&patched.contains("<row r=\"2\"><c r=\"A2\"><v>7</v></c></row>"),
          "Append a sparse row and expand dimension");
    const QByteArray empty=R"(<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><dimension ref="A1"/><sheetData/></worksheet>)";
    check(patchScalarCell(empty,999,2,"001",&patched,&error)&&
          patched.contains("ref=\"A1:C1000\"")&&patched.contains("<row r=\"1000\">")&&
          !patched.contains("<row r=\"999\">"),"Populate empty sheet without allocating intermediate rows");
    const QByteArray rowSpans=R"(<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><dimension ref="A1:A3"/><sheetData><row r="1" spans="1:1"/><row r="3"><c r="A3"><v>3</v></c></row></sheetData></worksheet>)";
    check(patchScalarCell(rowSpans,0,1,"2",&patched,&error)&&patched.contains("spans=\"1:2\"")&&
          patched.contains("<c r=\"B1\"><v>2</v></c>"),"Expand self-closing row and spans");
    check(patchScalarCell(rowSpans,1,0,"2",&patched,&error)&&
          patched.indexOf("<row r=\"2\">")<patched.indexOf("<row r=\"3\">"),"Insert new row in sorted order");
    check(!patchScalarCell(sparse,maxRows,0,"7",&patched,&error)&&
          !patchScalarCell(sparse,0,0,"=A1+1",&patched,&error),"Reject out-of-range and formula input");
    QVector<PlainCellChange> batch;
    check(parseGridTsv("001\t\"A \"\"B\"\"\"\r\n3\t4\r\n",0,0,&batch,&error)&&
          batch.size()==4&&batch[0].replacement=="001"&&batch[1].replacement=="A \"B\""&&
          batch[3].row==1&&batch[3].column==1,"Parse rectangular quoted TSV and CRLF clipboard");
    check(!parseGridTsv("1\t2\n3",0,0,&batch,&error)&&!parseGridTsv("=A1\t2",0,0,&batch,&error)&&
          !parseGridTsv("1\t2",0,maxColumns-1,&batch,&error),"Reject ragged, formula and overflowing clipboard batches");
    QByteArray atomic;
    check(verifyGridBatch(sparse,{{0,0,"5"},{0,1,"001"}},&atomic,&error)&&
          atomic.contains("<v>5</v>")&&atomic.contains("r=\"B1\" t=\"inlineStr\""),
          "Validate multiple cells before publishing a batch");
    QByteArray preciseBatch;
    QVector<PlainCellChange> preciseCells;
    check(parseGridTsv("9007199254740993\t123456789012345",0,0,&preciseCells,&error)&&
          verifyGridBatch(sparse,preciseCells,&preciseBatch,&error)&&
          preciseBatch.contains("r=\"A1\" s=\"2\" t=\"inlineStr\"")&&
          preciseBatch.contains("9007199254740993")&&
          preciseBatch.contains("<c r=\"B1\"><v>123456789012345</v></c>"),
          "Native clipboard batch retains exact long identifier and adjacent numeric value");
    const auto previous=atomic;
    check(!verifyGridBatch(sparse,{{0,0,"5"},{1,1,"=A1"}},&atomic,&error)&&atomic==previous,
          "Failed batch never publishes partial worksheet");
    check(!verifyGridBatch(sparse,{{0,0,"5"},{0,0,"6"}},&atomic,&error),"Reject duplicate cell in one batch");
    QStringList series;
    check(extendGridSeries("1","3",3,&series,&error)&&series==QStringList({"5","7","9"}),"AutoFill ascending numbers");
    check(extendGridSeries("10","7",3,&series,&error)&&series==QStringList({"4","1","-2"}),"AutoFill descending numbers");
    check(extendGridSeries("0.25","0.5",2,&series,&error)&&series==QStringList({"0.75","1"}),"AutoFill fractional step");
    check(extendGridSeries("2024-02-28","2024-02-29",2,&series,&error)&&series==QStringList({"2024-03-01","2024-03-02"}),"AutoFill leap-day ISO dates");
    check(extendGridSeries("SV001","SV003",2,&series,&error)&&series==QStringList({"SV005","SV007"}),"AutoFill identifier prefix and padding");
    check(extendGridSeries("001","002",2,&series,&error)&&series==QStringList({"003","004"}),"AutoFill leading-zero codes");
    const auto beforeSeries=series;
    check(!extendGridSeries("A001","B002",2,&series,&error)&&series==beforeSeries&&
          !extendGridSeries("1","2",nativeEditLimit+1,&series,&error),"Refuse ambiguous and oversized series atomically");
    NativeGeometryChanges geometry;geometry.rows.insert(0,30);geometry.rows.insert(1,22.5);geometry.columns.insert(1,18);
    const QByteArray geometryXml=R"(<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><cols><col min="1" max="3" width="10" style="2"/></cols><sheetData><row r="1" ht="15"><c r="A1"><v>8</v></c></row><row r="3"/></sheetData></worksheet>)";
    check(patchNativeGeometry(geometryXml,geometry,&patched,&error)&&
          patched.contains("min=\"1\" max=\"1\" width=\"10\" style=\"2\"")&&
          patched.contains("min=\"2\" max=\"2\" width=\"18\" style=\"2\"")&&
          patched.contains("min=\"3\" max=\"3\" width=\"10\" style=\"2\"")&&
          patched.contains("r=\"1\" ht=\"30\"")&&patched.contains("r=\"2\" ht=\"22.5\"")&&
          patched.contains("<c r=\"A1\"><v>8</v></c>"),"Geometry edits split column ranges and preserve original cells");
    check(patchNativeGeometry(empty,geometry,&patched,&error)&&patched.contains("<cols>")&&
          patched.contains("<row r=\"2\""),"Geometry edits create missing metadata in empty sheets");
    NativeGeometryChanges invalidGeometry;invalidGeometry.rows.insert(maxRows,20);
    const auto originalGeometry=patched;
    check(!patchNativeGeometry(empty,invalidGeometry,&patched,&error)&&patched==originalGeometry,"Invalid geometry does not publish a partial result");
    const QByteArray styleTarget=R"(<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><sheetData><row r="1"><c r="A1" t="s"><v>0</v></c><c r="B1" s="1"><v>12</v></c></row></sheetData></worksheet>)";
    NativeStyleChanges styleEdits;styleEdits.insert(cellKey(0,0),1);styleEdits.insert(cellKey(0,1),0);
    check(patchNativeStyles(styleTarget,styleEdits,2,&patched,&error)&&
          patched.contains("<c r=\"A1\" t=\"s\" s=\"1\"><v>0</v></c>")&&
          patched.contains("<c r=\"B1\" s=\"0\"><v>12</v></c>"),
          "Apply workbook styles without altering shared string reference or numeric content");
    const auto previousStyle=patched;
    styleEdits.insert(cellKey(0,2),1);
    check(!patchNativeStyles(styleTarget,styleEdits,2,&patched,&error)&&patched==previousStyle,
          "Reject missing style target atomically");
    QVector<PlainCellChange> large;
    for(int rr=0;rr<128;++rr)for(int cc=0;cc<16;++cc)
        large.append({rr,cc,QString::number(rr*16+cc)});
    clock.restart();
    QByteArray largeXml;
    check(patchScalarBatch(empty,large,&largeXml,&error)&&largeXml.contains("ref=\"A1:P128\"")&&
          largeXml.count("<c r=")==2048&&largeXml.contains("<c r=\"P128\"><v>2047</v></c>"),
          "One-pass batch creates 2048 sparse cells in ordered rows");
    qInfo()<<"2048-cell batch ms"<<clock.elapsed();
    check(patchScalarBatch(sparse,{{0,0,"A & B"},{0,1,"2"},{0,3,"5"},{2,2,"7"}},&patched,&error)&&
          patched.contains("ref=\"A1:D3\"")&&patched.contains("r=\"A1\" s=\"2\"")&&
          patched.indexOf("r=\"B1\"")<patched.indexOf("r=\"C1\"")&&patched.contains("<row r=\"3\">"),
          "Mixed existing cell replacement and new row insertion preserve style and order");
    NativeNumberFormats formats;
    const QByteArray styleXml=R"(<styleSheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><numFmts count="3"><numFmt numFmtId="164" formatCode="yyyy-mm-dd"/><numFmt numFmtId="165" formatCode="#,##0&quot; ₫&quot;"/><numFmt numFmtId="166" formatCode="unsupported"/></numFmts><cellXfs count="7"><xf numFmtId="0"/><xf numFmtId="4"/><xf numFmtId="10"/><xf numFmtId="164"/><xf numFmtId="165"/><xf numFmtId="166"/><xf numFmtId="21"/></cellXfs></styleSheet>)";
    check(parseNumberFormats(styleXml,&formats,&error)&&formats.cellXfs.size()==7,"Parse native style-to-number-format catalogue");
    check(formattedNumber("1234.5",1,formats)=="1,234.50"&&formattedNumber("0.125",2,formats)=="12.50%","Display grouped decimal and percent");
    check(formattedNumber("60",3,formats)=="1900-02-29"&&formattedNumber("61",3,formats)=="1900-03-01","Preserve Excel 1900 leap-day compatibility");
    check(formattedNumber("150000",4,formats)==QStringLiteral("150,000 ₫")&&formattedNumber("123.45",5,formats)=="123.45","VND format and unknown format fallback");
    check(formattedNumber("0.5",6,formats)=="12:00:00","Excel time serial");
    formats.date1904=true;
    check(formattedNumber("0",3,formats)=="1904-01-01","1904 date system");
    const QByteArray visualXml=R"(<styleSheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><fonts count="1"><font><name val="Arial"/><sz val="12"/><b/><i val="0"/><color rgb="FF123456"/></font></fonts><fills count="1"><fill><patternFill patternType="solid"><fgColor rgb="FFFEDCBA"/></patternFill></fill></fills><borders count="1"><border><left style="thin"><color rgb="FF112233"/></left><right style="dashed"/><top/><bottom style="double"/></border></borders><cellXfs count="1"><xf numFmtId="0" fontId="0" fillId="0" borderId="0"><alignment horizontal="center" vertical="top" wrapText="1"/></xf></cellXfs></styleSheet>)";
    NativeNumberFormats visual;
    check(parseNumberFormats(visualXml,&visual,&error)&&visual.fonts.size()==1&&visual.fills.size()==1&&visual.visuals.size()==1,"Parse native font and fill catalogue");
    if(!visual.fonts.isEmpty()&&!visual.fills.isEmpty()&&!visual.visuals.isEmpty()){
        check(visual.fonts.first().family=="Arial"&&visual.fonts.first().bold&&!visual.fonts.first().italic&&
              visual.fonts.first().pointSize==12&&visual.fonts.first().rgb=="#123456"&&visual.fills.first().rgb=="#FEDCBA"&&
              visual.visuals.first().horizontal=="center"&&visual.visuals.first().wrap,"Read font attributes, explicit colors and alignment");
        NativeSheetData visualData;visualData.formats=visual;
        NativeCell styled;styled.value="hello";styled.type="inlineStr";visualData.cells.insert(cellKey(0,0),styled);
        NativeGridModel styledModel;styledModel.setSheet(std::move(visualData));const auto ix=styledModel.index(0,0);
        const auto* border=styledModel.borderStyle(ix);
        check(styledModel.wraps(ix)&&border&&border->left.style=="thin"&&border->left.rgb=="#112233"&&
              border->right.style=="dashed"&&border->top.style.isEmpty()&&border->bottom.style=="double",
              "Native delegate receives cell-specific wrap and four-sided borders");
        check(styledModel.data(ix,Qt::ForegroundRole).value<QBrush>().color()==QColor("#123456")&&
              styledModel.data(ix,Qt::BackgroundRole).value<QBrush>().color()==QColor("#FEDCBA")&&
              styledModel.data(ix,Qt::TextAlignmentRole).toInt()==int(Qt::AlignHCenter|Qt::AlignTop),"Native grid paints explicit colors and alignment");
    }
    NativeGridModel formattedModel;NativeSheetData formattedData;formattedData.formats=formats;
    NativeCell percent;percent.type="n";percent.style=2;percent.value="0.125";
    formattedData.cells.insert(cellKey(0,0),percent);formattedModel.setSheet(std::move(formattedData));
    const auto percentIndex=formattedModel.index(0,0);
    check(formattedModel.data(percentIndex).toString()=="12.50%"&&formattedModel.formulaOrValue(percentIndex)=="0.125"&&
          formattedModel.rawValue(percentIndex)=="0.125","Formatted display does not change stored editing or clipboard value");
    check(formattedModel.styleDescription(2).contains("Percent")&&
          formattedModel.stylePreview(percentIndex,1,Qt::DisplayRole).toString()=="0.13"&&
          formattedModel.data(percentIndex).toString()=="12.50%"&&formattedModel.rawValue(percentIndex)=="0.125",
          "Contextual style preview changes only the sample, never the selected cell");
    check(!formattedModel.stylePreview(percentIndex,-1,Qt::DisplayRole).isValid()&&
          formattedModel.styleDescription(formattedModel.styleCount()).isEmpty(),"Invalid style preview safely refused");
    NativeGridModel model;model.setSheet(data);
    check(model.rowCount()==maxRows&&model.columnCount()==maxColumns,"Virtual grid exposes Excel dimensions");
    const auto blank=model.index(0,5);
    NativeCell inserted;inserted.type="inlineStr";inserted.value="new";
    check(model.restoreCell(blank,inserted)&&model.data(blank).toString()=="new"&&
          model.restoreCell(blank,std::nullopt)&&!model.data(blank).isValid(),
          "Undo newly inserted cell removes sparse allocation");
    check(model.data(model.index(maxRows-1,maxColumns-1)).toString()=="42"&&
          !model.data(model.index(500000,300)).isValid(),"Virtual grid accesses sparse cells");
    check(model.setPlainValue(model.index(maxRows-1,maxColumns-1),"43")&&model.data(model.index(maxRows-1,maxColumns-1)).toString()=="43"&&
          model.setPlainValue(model.index(maxRows-1,maxColumns-1),"42"),"Native grid stages and restores scalar edits");
    check(model.formulaOrValue(model.index(0,1))=="=1+2"&&
          model.data(model.index(0,1)).toString()=="3","Formula bar separates formula from cached display value");
    check(model.headerData(maxColumns-1,Qt::Horizontal).toString()=="XFD"&&
          model.headerData(maxRows-1,Qt::Vertical).toInt()==maxRows&&
          cellAddress(maxRows-1,maxColumns-1)=="XFD1048576","Excel grid headers and far-cell navigation");
    {
        NativeGridModel batchModel;batchModel.setSheet({});
        QVector<NativeGridModel::CellUpdate> updates;
        NativeCell value;value.type="inlineStr";value.value="batch";
        for(int r=10;r<30;++r)for(int c=20;c<40;++c)updates.append({r,c,value});
        int notifications=0;bool exact=true,allApplied=true;
        QObject::connect(&batchModel,&QAbstractItemModel::dataChanged,&batchModel,
            [&](const QModelIndex& first,const QModelIndex& last,const QList<int>&){
                ++notifications;
                exact=exact&&first.row()==10&&first.column()==20&&last.row()==29&&last.column()==39;
                allApplied=allApplied&&batchModel.rawValue(batchModel.index(29,39))=="batch";
            });
        check(batchModel.restoreCells(updates)&&notifications==1&&exact&&allApplied,
              "400-cell native edit is atomic and emits one exact repaint rectangle");
        batchModel.disconnect();
        for(auto& u:updates)u.cell.reset();
        check(batchModel.restoreCells(updates)&&!batchModel.data(batchModel.index(29,39)).isValid(),
              "Batch Undo removes inserted sparse cells");
        check(!batchModel.restoreCells({{10,20,value},{maxRows,0,value}})&&
              !batchModel.data(batchModel.index(10,20)).isValid(),
              "Invalid batch rejected before changing any cell");
        check(!batchModel.restoreCells({{10,20,value},{10,20,value}})&&
              !batchModel.data(batchModel.index(10,20)).isValid(),
              "Duplicate cell batch rejected atomically");
        int sparseSignals=0;bool singleCells=true;
        QObject::connect(&batchModel,&QAbstractItemModel::dataChanged,&batchModel,
            [&](const QModelIndex& first,const QModelIndex& last,const QList<int>&){
                ++sparseSignals;singleCells=singleCells&&first==last;
            });
        check(batchModel.restoreCells({{0,0,value},{maxRows-1,maxColumns-1,value}})&&
              sparseSignals==2&&singleCells,"Distant cells never invalidate the whole spreadsheet");
    }
    check(workbook.readSheet(1,&data,&error)&&data.cells.size()==1,"Load only requested second sheet");
    QTemporaryDir temp;
    const auto plainPath=temp.filePath("plain.xlsx"),savedPath=temp.filePath("saved.xlsx");
    ft::ZipReader sourceZip;QByteArray plain;
    const auto sheetPart=workbook.sheets().first().part;
    const bool prepared=temp.isValid()&&sourceZip.open(path,&error)&&
        dung::ooxml::readPart(sourceZip,sheetPart,&plain,&error);
    if(prepared)plain.replace("<f>1+2</f>","");
    const bool plainSaved=prepared&&dung::word::replaceZipEntries(path,plainPath,{{sheetPart,plain}},&error);
    check(plainSaved,"Prepare formula-free workbook using existing ZIP writer");
    if(plainSaved){
        const auto plainHash=dung::ooxml::fingerprint(plainPath);
        const bool saved=savePlainCellCopy(plainPath,plainHash,0,{{1,1,"old"},{1,1,"001"},{1,2,"12.5"}},savedPath,&error);
        check(saved,"Save expanded sparse row as verified XLSX copy");
        if(saved){
            NativeWorkbook reopened;NativeSheetData savedData;
            const bool loaded=reopened.open(savedPath,&error)&&reopened.readSheet(0,&savedData,&error);
            const auto* first=savedData.cell(1,1);const auto* second=savedData.cell(1,2);
            check(loaded&&first&&first->value=="001"&&first->type=="inlineStr"&&second&&second->value=="12.5",
                "Reopen saved cells with correct value and type");
            ft::ZipReader beforeZip,afterZip;
            bool preserved=beforeZip.open(plainPath,&error)&&afterZip.open(savedPath,&error);
            if(preserved)for(const auto& entry:beforeZip.entries()){
                if(entry.name==sheetPart)continue;
                const auto* other=afterZip.find(entry.name);
                if(!other||other->crc!=entry.crc||other->usize!=entry.usize||other->csize!=entry.csize){preserved=false;break;}
            }
            check(preserved,"Unrelated package parts retain original size and CRC");
            check(!savePlainCellCopy(plainPath,plainHash,0,{{1,1,"9"}},savedPath,&error),
                "Refuse overwriting an existing XLSX copy");
        }
        NativeGeometryChanges sizeOnly;sizeOnly.rows.insert(0,33);sizeOnly.columns.insert(1,17);
        const auto sizedPath=temp.filePath("resized.xlsx");
        check(savePlainCellCopy(plainPath,plainHash,0,{},sizedPath,&error,sizeOnly),"Geometry-only XLSX save passes reopen verification");
        NativeStyleChanges styleOnly;styleOnly.insert(cellKey(0,0),1);styleOnly.insert(cellKey(0,1),1);
        const auto styledPath=temp.filePath("styled.xlsx");
        const bool styledSaved=savePlainCellCopy(plainPath,plainHash,0,{},styledPath,&error,{},styleOnly);
        check(styledSaved,"Style-only XLSX save passes reopen verification");
        if(styledSaved){
            NativeWorkbook styledBook;NativeSheetData styledData;
            const bool loaded=styledBook.open(styledPath,&error)&&styledBook.readSheet(0,&styledData,&error);
            const auto* first=styledData.cell(0,0);const auto* second=styledData.cell(0,1);
            check(loaded&&first&&first->value==QStringLiteral("Tiếng Việt")&&first->style==1&&
                second&&second->value=="3"&&second->style==1,"Format painter preserves values on disk");
        }
        {
            NativeGridDialog dialog;
            dialog.setEditingAllowed(false);
            const bool opened=dialog.openWorkbook(plainPath,QStringLiteral("Dữ liệu"),&error);
            auto* view=dialog.findChild<QTableView*>();
            auto* grid=view?static_cast<NativeGridModel*>(view->model()):nullptr;
            check(opened&&grid&&!(grid->flags(grid->index(0,1))&Qt::ItemIsEditable)&&
                view->isColumnHidden(2),"Actual native dialog respects read-only access and saved geometry");
        }
        {
            NativeGridDialog dialog;
            const bool opened=dialog.openWorkbook(plainPath,QStringLiteral("Dữ liệu"),&error);
            auto* view=dialog.findChild<QTableView*>();
            auto* grid=view?static_cast<NativeGridModel*>(view->model()):nullptr;
            const auto ix=grid?grid->index(1,1):QModelIndex{};
            check(opened&&grid&&grid->setData(ix,QStringLiteral("19"))&&grid->rawValue(ix)=="19",
                "Actual native dialog routes in-grid edits through native validation");
        }
        check(plainHash==dung::ooxml::fingerprint(plainPath),"Native save never modifies source");
    }
    check(hash.size()==32&&hash==dung::ooxml::fingerprint(path),"Source unchanged");
    return failed?1:0;
}
