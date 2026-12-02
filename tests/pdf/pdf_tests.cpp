// SPDX-License-Identifier: MPL-2.0
// Kiểm thử thao tác PDF (PdfOps) với qpdf thật. Không cần giao diện; tự tạo PDF mẫu.
// Chạy: dung-pdftest   (đặt DUNG_QPDF nếu qpdf không nằm trong PATH)
#include "pdf/PdfOps.h"
#include "pdf/PdfOcr.h"
#include "pdf/PdfTextEdit.h"
#include "pdf/PdfEditSession.h"
#ifdef DUNG_HAVE_PDFIUM_EDIT
#include <fpdfview.h>
#include <fpdf_edit.h>
#include <fpdf_text.h>
#include <fpdf_save.h>
#endif

#include <QGuiApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QColor>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QRawFont>
#include <QMap>
#include <QVector>
#include <QStandardPaths>
#include <QProcess>
#include <QTemporaryDir>
#include <QTemporaryFile>

#include <cstdio>
#include <iostream>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

using namespace dungpdf;

static int g_fail = 0;
static int g_pass = 0;

#define CHECK(cond, msg)                                                                   \
    do {                                                                                   \
        if (cond) { ++g_pass; std::cout << "[ĐẠT]  " << QString(msg).toStdString() << "\n"; } \
        else { ++g_fail; std::cout << "[LỖI]  " << QString(msg).toStdString() << "  (" #cond ")\n"; } \
    } while (0)

#ifdef DUNG_HAVE_PDFIUM_EDIT
// Full embedded TrueType CID font, no Python PDF dependency and no font bundled.
static QByteArray unicodePdfFixture(){
#ifdef Q_OS_WIN
    QFile font(QDir(qEnvironmentVariable("WINDIR","C:/Windows")).filePath("Fonts/arial.ttf"));
#else
    QFile font("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
#endif
    if(!font.open(QIODevice::ReadOnly))return {};
    const QByteArray data=font.readAll();
    // Explicit Unicode-to-CID-to-glyph map: the fixture must not depend on
    // platform-specific aliases in PDFium's automatic TrueType cmap inversion.
    const QRawFont raw(data,24.0,QFont::PreferNoHinting);
    if(!raw.isValid())return {};
    const QStringList labels{QStringLiteral("Tiếng Việt"),QStringLiteral("Dũng Office")};
    const QString alphabet=labels.join(QString())+QStringLiteral("Việt Nam");
    QMap<ushort,uint32_t> cids;
    QByteArray cidMap(2,'\0'), pairs;
    for(const auto ch:alphabet){
        const ushort u=ch.unicode();
        if(cids.contains(u))continue;
        const auto glyphs=raw.glyphIndexesForString(QString(ch));
        if(glyphs.size()!=1||glyphs.first()==0||glyphs.first()>65535)return {};
        const uint32_t cid=uint32_t(cids.size()+1);
        cids.insert(u,cid);
        const auto glyph=glyphs.first();
        cidMap.append(char((glyph>>8)&255));cidMap.append(char(glyph&255));
        pairs+="<"+QByteArray::number(cid,16).rightJustified(4,'0')+"> <"+
            QByteArray::number(u,16).rightJustified(4,'0')+">\n";
    }
    const QByteArray cmap="/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n"
        "/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n"
        "/CMapName /DungUnicodeFixture def\n/CMapType 2 def\n"
        "1 begincodespacerange\n<0000> <FFFF>\nendcodespacerange\n"+
        QByteArray::number(cids.size())+" beginbfchar\n"+pairs+
        "endbfchar\nendcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n";
    FPDF_InitLibrary();
    auto doc=FPDF_CreateNewDocument();
    auto page=doc?FPDFPage_New(doc,0,595,842):nullptr;
    auto face=doc?FPDFText_LoadCidType2Font(doc,reinterpret_cast<const uint8_t*>(data.constData()),
                    uint32_t(data.size()),cmap.constData(),
                    reinterpret_cast<const uint8_t*>(cidMap.constData()),uint32_t(cidMap.size())):nullptr;
    bool ok=doc&&page&&face;
    if(ok){
        int y=700;
        for(const auto& label:labels){
            auto obj=FPDFPageObj_CreateTextObj(doc,face,24);
            if(!obj){ok=false;break;}
            QVector<uint32_t> codes;
            for(const auto ch:label)codes.append(cids.value(ch.unicode()));
            if(!FPDFText_SetCharcodes(obj,codes.constData(),size_t(codes.size()))){
                FPDFPageObj_Destroy(obj);ok=false;break;
            }
            FPDFPageObj_Transform(obj,1,0,0,1,72,y);y-=50;
            FPDFPage_InsertObject(page,obj);
        }
        if(ok)ok=FPDFPage_GenerateContent(page);
    }
    struct BytesWriter:FPDF_FILEWRITE{
        QByteArray bytes;
        BytesWriter(){version=1;WriteBlock=[](FPDF_FILEWRITE* self,const void* data,unsigned long size)->int{
            static_cast<BytesWriter*>(self)->bytes.append(static_cast<const char*>(data),qsizetype(size));return 1;
        };}
    } writer;
    if(ok)ok=FPDF_SaveAsCopy(doc,&writer,0);
    if(page)FPDF_ClosePage(page);
    if(face)FPDFFont_Close(face);
    if(doc)FPDF_CloseDocument(doc);
    // Independently reopen the source and require exact Unicode BEFORE the
    // edit. Log only synthetic fixture data to make failure actionable.
    if(ok){
        auto saved=FPDF_LoadMemDocument64(writer.bytes.constData(),size_t(writer.bytes.size()),nullptr);
        auto pg=saved?FPDF_LoadPage(saved,0):nullptr;
        auto tp=pg?FPDFText_LoadPage(pg):nullptr;
        ok=tp&&FPDFPage_CountObjects(pg)==labels.size();
        for(int i=0;ok&&i<labels.size();++i){
            auto obj=FPDFPage_GetObject(pg,i);
            const auto n=FPDFTextObj_GetText(obj,tp,nullptr,0);
            if(n<2||n>4096||n%2){ok=false;break;}
            QVector<FPDF_WCHAR> text(int(n/2));
            const auto got=FPDFTextObj_GetText(obj,tp,text.data(),n);
            const auto actual=QString::fromUtf16(reinterpret_cast<const char16_t*>(text.constData()),text.size()-1);
            ok=got==n&&text.last()==0&&actual==labels[i];
            if(!ok)std::cerr<<"Unicode fixture mismatch: expected "<<labels[i].toUtf8().toHex().constData()
                <<" got "<<actual.toUtf8().toHex().constData()<<std::endl;
        }
        if(tp)FPDFText_ClosePage(tp);
        if(pg)FPDF_ClosePage(pg);
        if(saved)FPDF_CloseDocument(saved);
    }
    FPDF_DestroyLibrary();
    return ok?writer.bytes:QByteArray();
}
#endif

// PDF tối thiểu hợp lệ (bảng xref đúng), `pages` trang, chữ có nhãn từng trang.
static QByteArray makePdf(int pages, const QString& label) {
    QByteArray out = "%PDF-1.4\n";
    QList<int> offs;
    auto obj = [&](const QByteArray& body) {
        offs << out.size();
        out += QByteArray::number(offs.size()) + " 0 obj\n" + body + "\nendobj\n";
    };
    obj("<< /Type /Catalog /Pages 2 0 R >>");
    QByteArray kids;
    for (int i = 0; i < pages; ++i) kids += QByteArray::number(4 + 2 * i) + " 0 R ";
    obj("<< /Type /Pages /Count " + QByteArray::number(pages) + " /Kids [ " + kids + "] >>");
    obj("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>");
    for (int i = 0; i < pages; ++i) {
        obj("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /F1 3 0 R >> >> /Contents " +
            QByteArray::number(5 + 2 * i) + " 0 R >>");
        const QByteArray text = "BT /F1 24 Tf 72 720 Td (" + label.toLatin1() + " " + QByteArray::number(i + 1) + ") Tj ET";
        obj("<< /Length " + QByteArray::number(text.size()) + " >>\nstream\n" + text + "\nendstream");
    }
    const int xrefPos = out.size();
    out += "xref\n0 " + QByteArray::number(offs.size() + 1) + "\n0000000000 65535 f \n";
    for (int o : offs) {
        char line[32];
        std::snprintf(line, sizeof line, "%010d 00000 n \n", o);
        out += line;
    }
    out += "trailer\n<< /Size " + QByteArray::number(offs.size() + 1) + " /Root 1 0 R >>\nstartxref\n" +
           QByteArray::number(xrefPos) + "\n%%EOF\n";
    return out;
}

static bool writeFile(const QString& path, const QByteArray& data) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}
static QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// JPEG 16x8 thật (không cần plugin ảnh của Qt), và bản có EXIF hướng 6 (xoay 90 độ).
static const char kJpeg[] = "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAgGBgcGBQgHBwcJCQgKDBQNDAsLDBkSEw8UHRofHh0aHBwgJC4nICIsIxwcKDcpLDAxNDQ0Hyc5PTgyPC4zNDL/2wBDAQkJCQwLDBgNDRgyIRwhMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjL/wAARCAAIABADASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwDkKKKK8U/TD//Z";
static const char kJpegExif6[] = "/9j/4AAQSkZJRgABAQAAAQABAAD/4QAiRXhpZgAATU0AKgAAAAgAAQESAAMAAAABAAYAAAAAAAD/2wBDAAgGBgcGBQgHBwcJCQgKDBQNDAsLDBkSEw8UHRofHh0aHBwgJC4nICIsIxwcKDcpLDAxNDQ0Hyc5PTgyPC4zNDL/2wBDAQkJCQwLDBgNDRgyIRwhMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjL/wAARCAAIABADASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwDkKKKK8U/TD//Z";

// PDF tùy ý: mỗi trang một nội dung; nullptr = không có /Contents; extra = thêm khóa vào từ điển trang.
struct PageSpec { const char* content; const char* extra; };
static QByteArray makeCustomPdf(const QList<PageSpec>& specs) {
    QByteArray out = "%PDF-1.4\n";
    QList<int> offs;
    auto obj = [&](const QByteArray& body) {
        offs << out.size();
        out += QByteArray::number(offs.size()) + " 0 obj\n" + body + "\nendobj\n";
    };
    obj("<< /Type /Catalog /Pages 2 0 R >>");
    QByteArray kids;
    int next = 4;
    QList<int> pageIds;
    for (const PageSpec& sp : specs) { pageIds << next; next += sp.content ? 2 : 1; }
    for (int id : pageIds) kids += QByteArray::number(id) + " 0 R ";
    obj("<< /Type /Pages /Count " + QByteArray::number(specs.size()) + " /Kids [ " + kids + "] >>");
    obj("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>");
    for (const PageSpec& sp : specs) {
        QByteArray page = "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /F1 3 0 R >> >> ";
        if (sp.extra) page += sp.extra;
        if (sp.content) page += " /Contents " + QByteArray::number(offs.size() + 2) + " 0 R";
        obj(page + " >>");
        if (sp.content) {
            const QByteArray c = sp.content;
            obj("<< /Length " + QByteArray::number(c.size()) + " >>\nstream\n" + c + "\nendstream");
        }
    }
    const int xrefPos = out.size();
    out += "xref\n0 " + QByteArray::number(offs.size() + 1) + "\n0000000000 65535 f \n";
    for (int o : offs) {
        char line[32];
        std::snprintf(line, sizeof line, "%010d 00000 n \n", o);
        out += line;
    }
    out += "trailer\n<< /Size " + QByteArray::number(offs.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + QByteArray::number(xrefPos) + "\n%%EOF\n";
    return out;
}

// Bản qpdf --qdf: luồng không nén, tìm được chuỗi trong lớp phủ/ảnh.
static QByteArray qdfOf(const QString& path) {
    const QString out = path + QStringLiteral(".qdf");
    QProcess p;
    p.start(findQpdf(), {QStringLiteral("--qdf"), QStringLiteral("--object-streams=disable"), path, out});
    p.waitForFinished(60000);
    const QByteArray b = readFile(out);
    QFile::remove(out);
    return b;
}

static int tempLeftovers(const QString& dir) {
    return QDir(dir).entryList({QStringLiteral("~dung-*")}, QDir::AllEntries | QDir::NoDotAndDotDot).size();
}

// Child mode: proxy the real qpdf, then create a competing destination after
// transformation, before PdfOps publishes. This exercises the actual write path.
static int raceProxy(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    const QString real=qEnvironmentVariable("DUNG_PDF_TEST_REAL_QPDF");
    const QString target=qEnvironmentVariable("DUNG_PDF_TEST_RACE_TARGET");
    if(real.isEmpty()||target.isEmpty())return 91;
    QProcess child;child.setProcessChannelMode(QProcess::ForwardedChannels);
    const auto args=app.arguments().mid(1);
    child.start(real,args);
    if(!child.waitForStarted(15000)||!child.waitForFinished(120000))return 92;
    if(child.exitStatus()!=QProcess::NormalExit)return 93;
    const int code=child.exitCode();
    if((code==0||code==3)&&!args.isEmpty()&&args.last().endsWith(QLatin1String("/result.pdf"))
        &&!args.contains(QStringLiteral("--check"))){
        QFile competing(target);
        const QByteArray bytes("competing writer");
        if(!competing.open(QIODevice::WriteOnly|QIODevice::NewOnly)||competing.write(bytes)!=bytes.size()||!competing.flush())return 94;
    }
    return code;
}

int main(int argc, char** argv) {
    if(qEnvironmentVariableIsSet("DUNG_PDF_TEST_ENCRYPTION_PROBE")){
        QCoreApplication app(argc,argv);
        const auto args=app.arguments().mid(1);
        if(args.contains(QStringLiteral("--show-npages"))){std::fputs("3\n",stdout);return 0;}
        if(args.contains(QStringLiteral("--is-encrypted"))){
            const auto mode=qgetenv("DUNG_PDF_TEST_ENCRYPTION_PROBE");
            if(mode=="diagnostic"){std::fputs("simulated qpdf inspection error\n",stderr);return 2;}
            if(mode=="unexpected")return 1;
            return 2;
        }
        return 90;
    }
    if(qEnvironmentVariableIsSet("DUNG_PDF_TEST_REAL_QPDF")&&qEnvironmentVariableIsSet("DUNG_PDF_TEST_RACE_TARGET"))
        return raceProxy(argc,argv);
    if(qgetenv("QT_QPA_PLATFORM").isEmpty()) {
#ifdef Q_OS_WIN
        // Windows native font database is necessary; no visible windows are created.
        qputenv("QT_QPA_PLATFORM","windows");
#else
        qputenv("QT_QPA_PLATFORM","offscreen");
#endif
    }
    QGuiApplication app(argc, argv);
    const QString qpdf = findQpdf();
    std::cout << "qpdf: " << (qpdf.isEmpty() ? "KHÔNG THẤY" : qpdf.toStdString()) << "\n";
    if (qpdf.isEmpty()) {
        std::cout << "KẾT QUẢ: LỖI (không có qpdf)\n";
        return 2;
    }

    QTemporaryDir tdir;
    const QString d = tdir.path();
    auto P = [&](const QString& n) { return d + QLatin1Char('/') + n; };
    const QString a = P(QStringLiteral("a.pdf")), b = P(QStringLiteral("b.pdf"));
    writeFile(a, makePdf(3, QStringLiteral("A")));
    writeFile(b, makePdf(2, QStringLiteral("B")));
    const QByteArray aBytes = readFile(a), bBytes = readFile(b);

    // --- parsePages
    QString perr;
    CHECK(parsePages(QStringLiteral("1-3,5,8-"), 9, &perr) == (QList<int>{0, 1, 2, 4, 7, 8}), "parsePages '1-3,5,8-' (9 trang)");
    CHECK(parsePages(QStringLiteral("2-"), 4) == (QList<int>{1, 2, 3}), "parsePages mở đầu cuối '2-'");
    for (const char* bad : {"0", "4", "3-1", "", "x", "1,,x", "1,,2", "1,", ",1", "1 2", "-", "+1", "1-2-3"}) {
        QString e;
        CHECK(parsePages(QString::fromLatin1(bad), 3, &e).isEmpty() && !e.isEmpty(), QStringLiteral("parsePages từ chối '%1'").arg(QString::fromLatin1(bad)));
    }

    CHECK(parsePages(QStringLiteral("1 - 3"),3,&perr)==(QList<int>{0,1,2}) && perr.isEmpty(),"page range spaces around dash");
    CHECK(parsePages(QStringLiteral("1-1000001"),1000001,&perr).isEmpty(),"reject excessive page expansion");

    // --- info
    const Info ia = info(a);
    CHECK(ia.ok && ia.pages == 3 && !ia.encrypted, "info: 3 trang, không mật khẩu");
    CHECK(!info(P(QStringLiteral("khong-co.pdf"))).ok, "info: tệp không tồn tại báo lỗi");

    // --- reorder: đủ trang, đúng thứ tự, giữ nguyên nguồn.
    const QString reordered = P(QStringLiteral("reorder.pdf"));
    CHECK(reorder({a, {}}, QStringLiteral("3,1,2"), reordered).ok && info(reordered).pages == 3, "Sắp xếp 3,1,2 đủ 3 trang");
    const QString first = P(QStringLiteral("reorder-first.pdf"));
    CHECK(extract({reordered, {}}, QStringLiteral("1"), first).ok && qdfOf(first).contains("(A 3)"), "Trang đầu bản sắp xếp là trang 3 gốc");
    CHECK(!reorder({a, {}}, QStringLiteral("1,1,3"), P(QStringLiteral("invalid-order.pdf"))).ok, "Từ chối trang trùng");
    CHECK(!reorder({a, {}}, QStringLiteral("1,3"), P(QStringLiteral("invalid-order.pdf"))).ok, "Từ chối thiếu trang");
    const auto identity=fingerprint(a);
    const auto visualDest=P(QStringLiteral("visual-order.pdf"));
    {
        const auto replacement=P("ocr-replacement.pdf"),whole=P("ocr-whole.pdf"),bad=P("ocr-bad-range.pdf");
        writeFile(replacement,makePdf(1,QStringLiteral("OCR")));
        const auto original=readFile(a);
        CHECK(replacePageRange({a,{}},2,{{replacement,{}}},identity,whole).ok&&
              info(whole).pages==3&&readFile(a)==original,"replace one OCR page and retain full document");
        CHECK(!replacePageRange({a,{}},4,{{replacement,{}}},identity,bad).ok&&
              !replacePageRange({a,{}},2,{{a,{}}},identity,bad).ok&&
              !replacePageRange({a,{}},2,{{replacement,{}}},QByteArray(32,'x'),bad).ok&&
              !QFile::exists(bad),"reject invalid OCR range, multi-page replacement and stale source");
    }
    CHECK(identity.size()==32&&organizePages({a,{}},{3,1},3,identity,visualDest).ok&&
          info(visualDest).pages==2,"visual organize combines reorder and removal");
    const auto visualFirst=P(QStringLiteral("visual-first.pdf"));
    CHECK(extract({visualDest,{}},QStringLiteral("1"),visualFirst).ok&&qdfOf(visualFirst).contains("(A 3)"),
          "visual organizer keeps exact chosen order");
    const auto invalidVisual=P(QStringLiteral("visual-invalid.pdf"));
    CHECK(!organizePages({a,{}},{1,1},3,identity,invalidVisual).ok&&
          !organizePages({a,{}},{4},3,identity,invalidVisual).ok&&
          !organizePages({a,{}},{},3,identity,invalidVisual).ok&&
          !organizePages({a,{}},{1},3,QByteArray(32,'x'),invalidVisual).ok&&!QFile::exists(invalidVisual),
          "visual organizer rejects invalid selection and stale fingerprint");
    CHECK(readFile(a)==aBytes,"visual organizer preserves original PDF bytes");
    CHECK(!reorder({a, {}}, QStringLiteral("3,1,2"), a, true).ok && readFile(a) == aBytes, "Không ghi đè nguồn khi sắp xếp");

    // --- remove specified pages, keep original order.
    const auto plan=planRemovePages(QStringLiteral("2,2"),3);
    CHECK(plan.ok&&plan.removed==1&&plan.retained==2&&plan.keepSpec=="1,3","delete duplicates count once");
    CHECK(!planRemovePages(QStringLiteral("1-3"),3).ok,"reject deleting all pages");
    CHECK(!planRemovePages(QStringLiteral("4"),3).ok,"reject out of range deletion");
    const auto removed=P(QStringLiteral("removed.pdf"));
    CHECK(removePages({a,{}},QStringLiteral("2"),3,removed).ok&&info(removed).pages==2,"delete page 2 from real PDF");
    const auto after=P(QStringLiteral("removed-last.pdf"));
    CHECK(extract({removed,{}},QStringLiteral("2"),after).ok&&qdfOf(after).contains("(A 3)"),"retained pages in original order");
    CHECK(!removePages({a,{}},QStringLiteral("2"),4,P(QStringLiteral("changed.pdf"))).ok&&!QFile::exists(P(QStringLiteral("changed.pdf"))),"reject changed source page count");
    CHECK(!removePages({a,{}},QStringLiteral("2"),3,removed).ok,"refuse existing output");
    CHECK(!removePages({a,{}},QStringLiteral("2"),3,a).ok&&readFile(a)==aBytes,"source unchanged");
    // --- merge
    Result r = merge({{a, {}}, {b, {}}}, P(QStringLiteral("gop.pdf")));
    CHECK(r.ok && info(P(QStringLiteral("gop.pdf"))).pages == 5, "gộp 3+2 thành 5 trang");
    CHECK(readFile(a) == aBytes && readFile(b) == bBytes, "gộp: hai tệp nguồn giữ nguyên từng byte");
    r = merge({{a, {}}, {b, {}}}, P(QStringLiteral("gop.pdf")));
    CHECK(!r.ok && !r.error.isEmpty(), "gộp: từ chối khi đích đã tồn tại");
    const QByteArray oldGop = readFile(P(QStringLiteral("gop.pdf")));
    r = merge({{a, {}}, {b, {}}}, P(QStringLiteral("gop.pdf")), true);
    CHECK(r.ok && !r.backup.isEmpty() && readFile(r.backup) == oldGop, "gộp: thay thế có sao lưu đúng nội dung cũ");
    r = merge({{a, {}}, {b, {}}}, a, true);
    CHECK(!r.ok && readFile(a) == aBytes, "gộp: không được ghi đè lên chính tệp nguồn");
    r = merge({{a, {}}}, P(QStringLiteral("mot.pdf")));
    CHECK(!r.ok, "gộp: cần ít nhất hai tệp");

    const QString alias=P(QStringLiteral("source-hardlink.pdf"));
#ifdef Q_OS_WIN
    const bool linked=CreateHardLinkW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(alias).utf16()),
        reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(a).utf16()),nullptr)!=0;
#else
    const bool linked=::link(QFile::encodeName(a).constData(),QFile::encodeName(alias).constData())==0;
#endif
    if(linked){
        CHECK(!extract({a,{}},QStringLiteral("1"),alias,true).ok && readFile(alias)==aBytes && readFile(a)==aBytes,
              "reject hardlink destination even with replacement consent");
    }else std::cout<<"SKIP hardlink unavailable on test filesystem\n";
#ifndef Q_OS_WIN
    const QString dangling=P(QStringLiteral("dangling.pdf")), absent=P(QStringLiteral("absent.pdf"));
    if(::symlink(QFile::encodeName(absent).constData(),QFile::encodeName(dangling).constData())==0){
        CHECK(!extract({a,{}},QStringLiteral("1"),dangling,true).ok && QFileInfo(dangling).isSymLink() && !QFileInfo::exists(absent),
              "reject dangling symlink without replacing or creating target");
    }
#endif
    CHECK(!extract({a,{}},QStringLiteral("1"),d,true).ok,"reject directory destination");

    // The destination did not exist at operation start, but is created by
    // another writer after qpdf finishes. The native output must not clobber it.
    const QString raceTarget=P(QStringLiteral("race.pdf"));
    {
        const QByteArray oldQpdf=qgetenv("DUNG_QPDF");
        const bool hadQpdf=qEnvironmentVariableIsSet("DUNG_QPDF");
        qputenv("DUNG_PDF_TEST_REAL_QPDF",qpdf.toUtf8());
        qputenv("DUNG_PDF_TEST_RACE_TARGET",raceTarget.toUtf8());
        qputenv("DUNG_QPDF",QCoreApplication::applicationFilePath().toUtf8());
        const auto racing=extract({a,{}},QStringLiteral("1"),raceTarget,false);
        if(hadQpdf)qputenv("DUNG_QPDF",oldQpdf);else qunsetenv("DUNG_QPDF");
        qunsetenv("DUNG_PDF_TEST_REAL_QPDF");qunsetenv("DUNG_PDF_TEST_RACE_TARGET");
        CHECK(!racing.ok && readFile(raceTarget)=="competing writer" && readFile(a)==aBytes,
              "competing destination created during qpdf is not overwritten");
        CHECK(tempLeftovers(d)==0,"no temporary output after competing writer");
    }

    // --- tên tiếng Việt có dấu và dấu cách
    const QString vn = P(QStringLiteral("Báo cáo tháng 1 Dũng.pdf"));
    CHECK(QFile::copy(a, vn), "tạo tệp tên tiếng Việt");
    r = merge({{vn, {}}, {b, {}}}, P(QStringLiteral("Gộp tiếng Việt.pdf")));
    CHECK(r.ok && info(P(QStringLiteral("Gộp tiếng Việt.pdf"))).pages == 5, "gộp với tên tệp tiếng Việt");

    // --- extract
    r = extract({a, {}}, QStringLiteral("1,3"), P(QStringLiteral("tach.pdf")));
    CHECK(r.ok && info(P(QStringLiteral("tach.pdf"))).pages == 2, "tách trang '1,3' còn 2 trang");
    r = extract({a, {}}, QStringLiteral("9"), P(QStringLiteral("tach9.pdf")));
    CHECK(!r.ok && !QFileInfo::exists(P(QStringLiteral("tach9.pdf"))), "tách: khoảng trang sai bị từ chối, không tạo tệp");

    // --- splitEach
    QDir(d).mkdir(QStringLiteral("split"));
    r = splitEach({a, {}}, P(QStringLiteral("split")));
    CHECK(r.ok && r.files.size() == 3 && QFileInfo::exists(P(QStringLiteral("split/a-trang001.pdf"))) &&
              QFileInfo::exists(P(QStringLiteral("split/a-trang003.pdf"))),
          "tách mỗi trang một tệp: 3 tệp a-trangNNN.pdf");
    bool allOne = r.ok;
    for (const QString& f : r.files) allOne = allOne && info(f).pages == 1;
    CHECK(allOne, "mỗi tệp tách ra có đúng 1 trang");
    r = splitEach({a, {}}, P(QStringLiteral("split")));
    CHECK(!r.ok && tempLeftovers(P(QStringLiteral("split"))) == 0, "tách lần hai bị từ chối (không ghi đè), không còn thư mục tạm");

    // --- rotate
    r = rotate({a, {}}, QStringLiteral("1"), 90, P(QStringLiteral("xoay.pdf")));
    CHECK(r.ok && readFile(P(QStringLiteral("xoay.pdf"))).contains("/Rotate 90"), "xoay trang 1 thêm 90 độ");
    CHECK(readFile(a) == aBytes, "xoay: tệp nguồn giữ nguyên");
    CHECK(!rotate({a, {}}, QStringLiteral("1"), 45, P(QStringLiteral("x45.pdf"))).ok, "xoay: từ chối góc không phải bội của 90");
    CHECK(!rotate({a, {}}, QStringLiteral("1"), 360, P(QStringLiteral("x360.pdf"))).ok, "xoay: góc 360 độ không có gì để làm");
    r = rotate({a, {}}, QStringLiteral("1-"), -90, P(QStringLiteral("xoay-trai.pdf")));
    CHECK(r.ok && readFile(P(QStringLiteral("xoay-trai.pdf"))).contains("/Rotate 270"), "xoay -90 độ thành 270");
    const QString rotateAll=P(QStringLiteral("rotate-all-empty.pdf"));
    r=rotate({a,{}},QStringLiteral("   "),90,rotateAll);
    CHECK(r.ok&&info(rotateAll).pages==3&&readFile(rotateAll).count("/Rotate 90")==3,"blank rotation selection rotates every page");
    const QString rotateOverlap=P(QStringLiteral("rotate-overlap.pdf"));
    r=rotate({a,{}},QStringLiteral("1,1-2,2"),90,rotateOverlap);
    CHECK(r.ok&&info(rotateOverlap).pages==3&&readFile(rotateOverlap).count("/Rotate 90")==2&&!readFile(rotateOverlap).contains("/Rotate 180"),"overlapping page ranges rotate each page once");
    CHECK(!rotate({a,{}},QStringLiteral("4"),90,P(QStringLiteral("rotate-invalid.pdf"))).ok&&!QFile::exists(P(QStringLiteral("rotate-invalid.pdf"))),"invalid rotation range publishes nothing");
    CHECK(readFile(a)==aBytes,"blank and overlapping rotations preserve source bytes");

    // --- compress
    r = compress({a, {}}, P(QStringLiteral("nen.pdf")));
    CHECK(r.ok && info(P(QStringLiteral("nen.pdf"))).pages == 3, "nén giữ nguyên số trang");
    CHECK(readFile(a) == aBytes, "nén: tệp nguồn giữ nguyên");

    // --- tệp hỏng
    QByteArray cut = aBytes.left(aBytes.size() / 2);
    const QString bad = P(QStringLiteral("hong.pdf"));
    writeFile(bad, cut);
    Info ib = info(bad);
    {   // chẩn đoán: qpdf trả gì với tệp cắt cụt
        QProcess dp;
        dp.start(findQpdf(), {QStringLiteral("--show-npages"), bad});
        dp.waitForFinished(60000);
        std::printf("CHẨN ĐOÁN tệp cắt cụt: mã=%d trang=%s lỗi=%s\n", dp.exitCode(),
                    dp.readAllStandardOutput().trimmed().constData(),
                    dp.readAllStandardError().left(200).constData());
    }
    CHECK((!ib.ok && !ib.error.isEmpty()) || (ib.ok && !ib.warning.isEmpty()), "tệp bị cắt cụt: báo lỗi hoặc cảnh báo đã phục hồi");
    writeFile(P(QStringLiteral("khong-phai-pdf.pdf")), "khong phai pdf");
    CHECK(!info(P(QStringLiteral("khong-phai-pdf.pdf"))).ok, "tệp không phải PDF: báo lỗi");
    r = merge({{bad, {}}, {b, {}}}, P(QStringLiteral("gop-hong.pdf")));
    CHECK((!r.ok && !QFileInfo::exists(P(QStringLiteral("gop-hong.pdf")))) || (r.ok && !r.warnings.isEmpty()),
          "gộp với tệp hỏng: từ chối, hoặc ghi kết quả kèm cảnh báo");
    CHECK(readFile(bad) == cut, "gộp với tệp hỏng: tệp nguồn giữ nguyên");

    // Encryption inspection errors must never be treated as an unencrypted file.
    {
        const auto old=qgetenv("DUNG_QPDF");const bool had=qEnvironmentVariableIsSet("DUNG_QPDF");
        qputenv("DUNG_QPDF",QCoreApplication::applicationFilePath().toUtf8());
        qputenv("DUNG_PDF_TEST_ENCRYPTION_PROBE","unexpected");
        CHECK(!info(a).ok,"unexpected encryption probe status refused");
        qputenv("DUNG_PDF_TEST_ENCRYPTION_PROBE","diagnostic");
        CHECK(!info(a).ok,"status 2 with error diagnostics refused");
        qputenv("DUNG_PDF_TEST_ENCRYPTION_PROBE","plain");
        const auto plain=info(a);
        CHECK(plain.ok&&!plain.encrypted&&plain.pages==3,"silent status 2 is unencrypted");
        qunsetenv("DUNG_PDF_TEST_ENCRYPTION_PROBE");
        if(had)qputenv("DUNG_QPDF",old);else qunsetenv("DUNG_QPDF");
    }
    const auto ownerOnly=P(QStringLiteral("owner-only.pdf"));
    {
        QProcess p;
        p.start(qpdf,{QStringLiteral("--encrypt"),QStringLiteral(""),QStringLiteral("owner-only-test"),QStringLiteral("256"),
            QStringLiteral("--"),a,ownerOnly});
        const bool finished=p.waitForFinished(60000);
        CHECK(finished&&p.exitStatus()==QProcess::NormalExit&&p.exitCode()==0&&QFileInfo::exists(ownerOnly),"create owner-password-only fixture");
        const auto ownerInfo=info(ownerOnly);
        CHECK(ownerInfo.ok&&ownerInfo.encrypted&&ownerInfo.pages==3,"encrypted PDF with empty user password still requires encryption warning");
    }
    // Empty user password still means the source is encrypted. Export
    // after UI consent must report that the result has lost protection.
    const auto ownerBytes=readFile(ownerOnly);
    const auto ownerExtract=P(QStringLiteral("owner-extracted.pdf"));
    const auto ownerResult=extract({ownerOnly,{}},QStringLiteral("1"),ownerExtract);
    const auto ownerOutput=info(ownerExtract);
    CHECK(ownerResult.ok&&ownerOutput.ok&&!ownerOutput.encrypted&&ownerOutput.pages==1,"owner-only PDF extraction produces readable one-page copy");
    CHECK(ownerResult.warnings.join(QStringLiteral(" ")).contains(QStringLiteral("Kết quả không còn mật khẩu.")),"owner-only PDF extraction reports decryption");
    CHECK(readFile(ownerOnly)==ownerBytes,"owner-only PDF source remains byte-identical");
    // --- mật khẩu
    const QString enc = P(QStringLiteral("mat-khau.pdf"));
    {
        QProcess p;
        p.start(qpdf, {QStringLiteral("--encrypt"), QStringLiteral("1234"), QStringLiteral("owner"), QStringLiteral("256"),
                       QStringLiteral("--"), a, enc});
        p.waitForFinished(60000);
        CHECK(p.exitCode() == 0 && QFileInfo::exists(enc), "tạo PDF mã hóa để thử");
    }
    const QByteArray encBytes = readFile(enc);
    {   // chẩn đoán: cách đưa mật khẩu cho qpdf
        QTemporaryFile pf;
        if (pf.open()) { pf.write("1234"); pf.close(); }
        const QStringList variants[] = {
            {QStringLiteral("--password-file=") + pf.fileName(), QStringLiteral("--show-npages"), enc},
            {QStringLiteral("--password=1234"), QStringLiteral("--show-npages"), enc},
            {QStringLiteral("--password-file=") + QDir::toNativeSeparators(pf.fileName()), QStringLiteral("--show-npages"), enc}};
        for (const QStringList& v : variants) {
            QProcess dp;
            dp.start(findQpdf(), v);
            dp.waitForFinished(60000);
            std::printf("CHẨN ĐOÁN mật khẩu [%s]: mã=%d ra=%s lỗi=%s\n", v.value(0).left(24).toUtf8().constData(),
                        dp.exitCode(), dp.readAllStandardOutput().trimmed().constData(),
                        dp.readAllStandardError().left(200).constData());
        }
    }
    Info ie = info(enc);
    CHECK(!ie.ok && ie.needPassword, "tệp mật khẩu: báo cần mật khẩu");
    CHECK(info(enc, QStringLiteral("sai")).needPassword, "tệp mật khẩu: mật khẩu sai vẫn báo cần mật khẩu");
    ie = info(enc, QStringLiteral("1234"));
    CHECK(ie.ok && ie.pages == 3 && ie.encrypted, "tệp mật khẩu: mở đúng với mật khẩu đúng");
    r = extract({enc, {}}, QStringLiteral("1"), P(QStringLiteral("giai-ma-thieu.pdf")));
    CHECK(!r.ok && r.needPassword, "tách tệp mật khẩu khi thiếu mật khẩu bị từ chối");
    r = extract({enc, QStringLiteral("1234")}, QStringLiteral("1-2"), P(QStringLiteral("giai-ma.pdf")));
    CHECK(r.ok && info(P(QStringLiteral("giai-ma.pdf"))).pages == 2 && !info(P(QStringLiteral("giai-ma.pdf"))).encrypted,
          "tách tệp mật khẩu: kết quả mở không cần mật khẩu");
    CHECK(!r.warnings.isEmpty(), "tách tệp mật khẩu: có cảnh báo kết quả không còn mật khẩu");
    CHECK(readFile(enc) == encBytes, "tệp mật khẩu nguồn giữ nguyên từng byte");


    // ======== Đánh số trang ========
    {
        NumberOptions no;
        no.format = QStringLiteral("Trang {n}/{total}");
        r = addPageNumbers({a, {}}, no, P(QStringLiteral("so.pdf")));
        const QByteArray q = r.ok ? qdfOf(P(QStringLiteral("so.pdf"))) : QByteArray();
        CHECK(r.ok && info(P(QStringLiteral("so.pdf"))).pages == 3, "đánh số trang: kết quả 3 trang");
        CHECK(q.contains("(Trang 1/3) Tj") && q.contains("(Trang 2/3) Tj") && q.contains("(Trang 3/3) Tj"), "đánh số trang: có 'Trang 1/3'..'Trang 3/3' trong nội dung");
        CHECK(readFile(a) == aBytes, "đánh số trang: tệp nguồn giữ nguyên từng byte");
        r = addPageNumbers({a, {}}, no, P(QStringLiteral("so.pdf")));
        CHECK(!r.ok && !r.error.isEmpty(), "đánh số trang: từ chối khi đích đã tồn tại");
        r = addPageNumbers({a, {}}, no, a, true);
        CHECK(!r.ok && readFile(a) == aBytes, "đánh số trang: không được ghi đè lên tệp nguồn");
        NumberOptions part;
        part.pages = QStringLiteral("2-");
        part.start = 1;
        part.pos = Position::TopRight;
        r = addPageNumbers({a, {}}, part, P(QStringLiteral("so2.pdf")));
        const QByteArray q2 = r.ok ? qdfOf(P(QStringLiteral("so2.pdf"))) : QByteArray();
        CHECK(r.ok && q2.contains("(1) Tj") && q2.contains("(2) Tj") && !q2.contains("(3) Tj"), "đánh số trang '2-': trang 2 là số 1, trang 3 là số 2, không có số 3");
        NumberOptions vn;
        vn.format = QString::fromUtf8("Trang số {n}/{total}");
        vn.pages=QStringLiteral("2-3");vn.start=7;
        const auto vnPath=P(QStringLiteral("so-vn.pdf"));
        r=addPageNumbers({a,{}},vn,vnPath);
        const auto vnQ=r.ok?qdfOf(vnPath):QByteArray();
        CHECK(r.ok&&info(vnPath).pages==3,QStringLiteral("đánh số tiếng Việt: đủ trang — ")+r.error);
        CHECK(vnQ.contains("/ToUnicode")&&(vnQ.contains("/FontFile2")||vnQ.contains("/FontFile3")),"số trang Unicode có font nhúng");
        CHECK(vnQ.contains("(A 1) Tj")&&vnQ.contains("(A 2) Tj")&&vnQ.contains("(A 3) Tj"),"số trang Unicode giữ chữ vector gốc");
        const auto reader=QStandardPaths::findExecutable(QStringLiteral("pdftotext"));
        if(!reader.isEmpty()&&r.ok){
            for(int page=1;page<=3;++page){
                QProcess proc;
                proc.start(reader,{QStringLiteral("-enc"),QStringLiteral("UTF-8"),QStringLiteral("-f"),QString::number(page),
                    QStringLiteral("-l"),QString::number(page),vnPath,QStringLiteral("-")});
                const bool ok=proc.waitForStarted(3000)&&proc.waitForFinished(15000)&&proc.exitStatus()==QProcess::NormalExit&&proc.exitCode()==0;
                const auto txt=QString::fromUtf8(proc.readAllStandardOutput()).normalized(QString::NormalizationForm_C).simplified();
                const bool correct=page==1?!txt.contains(QStringLiteral("Trang số")):txt.count(QStringLiteral("Trang số %1/8").arg(page+5))==1;
                CHECK(ok&&correct,QStringLiteral("đọc số trang Unicode %1: %2").arg(page).arg(txt));
            }
        }
        CHECK(readFile(a)==aBytes,"đánh số Unicode giữ nguyên nguồn");
        vn.format=QStringLiteral("Trang\n{n}");
        const auto badVN=P(QStringLiteral("so-vn-loi.pdf"));
        CHECK(!addPageNumbers({a,{}},vn,badVN).ok&&!QFileInfo::exists(badVN),"từ chối số trang nhiều dòng");
        NumberOptions oversized;
        oversized.format=QString(200,QLatin1Char('W'));oversized.fontSize=72;
        const auto tooWide=P(QStringLiteral("so-qua-rong.pdf"));
        CHECK(!addPageNumbers({a,{}},oversized,tooWide).ok&&!QFileInfo::exists(tooWide),"từ chối số trang ASCII quá rộng");
        CHECK(readFile(a)==aBytes,"từ chối số trang quá rộng giữ nguyên nguồn");
        NumberOptions diag;
        diag.pos = Position::Diagonal;
        CHECK(!addPageNumbers({a, {}}, diag, P(QStringLiteral("so-cheo.pdf"))).ok, "đánh số trang: vị trí đường chéo bị từ chối");
        NumberOptions badp;
        badp.pages = QStringLiteral("9");
        CHECK(!addPageNumbers({a, {}}, badp, P(QStringLiteral("so9.pdf"))).ok, "đánh số trang: khoảng trang sai bị từ chối");
        // trang đã xoay 90 độ vẫn đánh số được (đã tạo xoay.pdf ở trên)
        r = addPageNumbers({P(QStringLiteral("xoay.pdf")), {}}, no, P(QStringLiteral("so-xoay.pdf")));
        CHECK(r.ok && info(P(QStringLiteral("so-xoay.pdf"))).pages == 3 && readFile(P(QStringLiteral("so-xoay.pdf"))).contains("/Rotate 90"),
              "đánh số trang: trang xoay 90 độ vẫn giữ xoay và có số");
        const QString ptt = QStandardPaths::findExecutable(QStringLiteral("pdftotext"));
        if (!ptt.isEmpty()) {  // chẩn đoán thêm, không dùng để kết luận
            QProcess pp;
            pp.start(ptt, {P(QStringLiteral("so.pdf")), QStringLiteral("-")});
            pp.waitForFinished(30000);
            std::printf("CHẨN ĐOÁN pdftotext so.pdf: %s\n", pp.readAllStandardOutput().simplified().left(160).constData());
        }
        // tệp mật khẩu
        r = addPageNumbers({enc, {}}, no, P(QStringLiteral("so-mk.pdf")));
        CHECK(!r.ok && r.needPassword, "đánh số trang: tệp mật khẩu thiếu mật khẩu bị từ chối");
        r = addPageNumbers({enc, QStringLiteral("1234")}, no, P(QStringLiteral("so-mk.pdf")));
        CHECK(r.ok && !r.warnings.isEmpty() && !info(P(QStringLiteral("so-mk.pdf"))).encrypted, "đánh số trang: tệp mật khẩu đúng mật khẩu, kèm cảnh báo mất mật khẩu");
    }

    // ======== Ảnh thử ========
    const QString png = P(QStringLiteral("anh rgb.png")), pngA = P(QStringLiteral("anh trong suot.png")), pngP = P(QStringLiteral("anh doc.png"));
    const QString jpg = P(QStringLiteral("anh.jpg")), jpg6 = P(QStringLiteral("anh-exif6.jpg"));
    {
        QImage i1(40, 30, QImage::Format_RGB32);
        i1.fill(QColor(10, 120, 200));
        QImage i2(20, 20, QImage::Format_ARGB32);
        i2.fill(QColor(0, 0, 255, 128));
        QImage i3(30, 40, QImage::Format_RGB32);
        i3.fill(QColor(0, 160, 0));
        CHECK(i1.save(png, "PNG") && i2.save(pngA, "PNG") && i3.save(pngP, "PNG"), "tạo ảnh PNG thử");
        CHECK(writeFile(jpg, QByteArray::fromBase64(kJpeg)) && writeFile(jpg6, QByteArray::fromBase64(kJpegExif6)), "tạo ảnh JPEG thử");
    }
    const QByteArray jpgBytes = readFile(jpg), pngBytes = readFile(png);

    // ======== Đóng dấu ========
    {
        StampOptions st;
        st.text = QStringLiteral("BAN NHAP");
        r = stamp({a, {}}, st, P(QStringLiteral("dau.pdf")));
        const QByteArray q = r.ok ? qdfOf(P(QStringLiteral("dau.pdf"))) : QByteArray();
        CHECK(r.ok && info(P(QStringLiteral("dau.pdf"))).pages == 3, "đóng dấu chữ: kết quả 3 trang");
        CHECK(q.contains("(BAN NHAP) Tj") && q.contains("/ca 0.3"), "đóng dấu chữ: có chữ và độ đậm 0.3 trong nội dung");
        CHECK(readFile(a) == aBytes, "đóng dấu: tệp nguồn giữ nguyên từng byte");
        const auto insertedText=P("inserted-vietnamese-text.pdf"),badInsert=P("bad-inserted-text.pdf");
        const auto sourceIdentity=fingerprint(a);
        const auto inserted=dungpdf::insertPageText({a,{}},2,.5,.5,QStringLiteral("Dũng Office"),14,sourceIdentity,insertedText);
        CHECK(inserted.ok&&info(insertedText).pages==3&&fingerprint(a)==sourceIdentity&&qdfOf(insertedText).contains("/ToUnicode"),
              "insert Vietnamese vector text while retaining original document");
        CHECK(!dungpdf::insertPageText({a,{}},2,.5,.5,QStringLiteral("Dũng Office"),14,QByteArray(32,'x'),badInsert).ok&&
              !dungpdf::insertPageText({a,{}},2,1.5,.5,QStringLiteral("Dũng Office"),14,sourceIdentity,badInsert).ok&&
              !QFile::exists(badInsert),"reject stale source and invalid text position");
        StampOptions sv;
        sv.text = QString::fromUtf8("BẢN NHÁP");
        sv.pages=QStringLiteral("2");sv.pos=Position::Custom;sv.fontSize=28;sv.opacity=0.7;
        const QString vietnamese=P(QStringLiteral("dau-vn.pdf"));
        const auto vr=stamp({a,{}},sv,vietnamese);
        CHECK(vr.ok && info(vietnamese).pages==3,QStringLiteral("đóng dấu chữ Việt Unicode: đủ trang — ")+vr.error);
        const auto vq=vr.ok?qdfOf(vietnamese):QByteArray();
        CHECK(vq.contains("/ToUnicode") && (vq.contains("/FontFile2")||vq.contains("/FontFile3")),"lớp chữ Việt có font nhúng và bản đồ Unicode");
        CHECK(vq.contains("(A 1) Tj") && vq.contains("(A 2) Tj") && vq.contains("(A 3) Tj"),"giữ chữ vector gốc");
        const QString reader=QStandardPaths::findExecutable(QStringLiteral("pdftotext"));
        if(!reader.isEmpty()&&vr.ok){
            // Specify encoding explicitly instead of inheriting platform/reader defaults.
            // Normalize whitespace only (never strip accents or replace characters).
            for(int page=1;page<=3;++page){
                QProcess proc;
                proc.start(reader,{QStringLiteral("-enc"),QStringLiteral("UTF-8"),QStringLiteral("-f"),QString::number(page),
                    QStringLiteral("-l"),QString::number(page),vietnamese,QStringLiteral("-")});
                const bool ok=proc.waitForStarted(3000)&&proc.waitForFinished(15000)&&proc.exitStatus()==QProcess::NormalExit&&proc.exitCode()==0;
                const auto raw=proc.readAllStandardOutput();
                const auto text=QString::fromUtf8(raw).normalized(QString::NormalizationForm_C).simplified();
                const bool correct=text.count(QStringLiteral("BẢN NHÁP"))==(page==2?1:0);
                CHECK(ok&&correct,QStringLiteral("đọc lại Unicode trang %1: %2; UTF-8 hex=%3; stderr=%4")
                    .arg(page).arg(text).arg(QString::fromLatin1(raw.toHex())).arg(QString::fromUtf8(proc.readAllStandardError())));
            }
        }
        CHECK(readFile(a)==aBytes,"lớp chữ Việt không sửa nguồn");
        sv.text=QStringLiteral("Dòng 1\nDòng 2");
        CHECK(!stamp({a,{}},sv,P(QStringLiteral("dau-vn-loi.pdf"))).ok,"từ chối dấu nhiều dòng");
        CHECK(!stamp({a, {}}, StampOptions(), P(QStringLiteral("dau-rong.pdf"))).ok, "đóng dấu: thiếu chữ và ảnh bị từ chối");
        StampOptions oversized;
        oversized.text=QString(200,QLatin1Char('W'));oversized.fontSize=400;
        for(const auto pos:{Position::Diagonal,Position::TopLeft,Position::Custom}){
            oversized.pos=pos;
            const auto tooWide=P(QStringLiteral("dau-qua-rong-%1.pdf").arg(int(pos)));
            CHECK(!stamp({a,{}},oversized,tooWide).ok&&!QFileInfo::exists(tooWide),"từ chối dấu chữ ASCII quá rộng");
        }
        CHECK(readFile(a)==aBytes,"từ chối dấu quá rộng giữ nguyên nguồn");
        StampOptions one;
        one.text = QStringLiteral("CHI TRANG 2");
        one.pages = QStringLiteral("2");
        one.pos = Position::TopLeft;
        r = stamp({a, {}}, one, P(QStringLiteral("dau-t2.pdf")));
        CHECK(r.ok && qdfOf(P(QStringLiteral("dau-t2.pdf"))).count("(CHI TRANG 2) Tj") == 1, "đóng dấu trang '2': chữ xuất hiện đúng một lần");
        StampOptions custom = one;
        custom.pos = Position::Custom; custom.xPercent = 0; custom.yPercent = 0; custom.opacity = 1;
        r = stamp({a, {}}, custom, P(QStringLiteral("dau-custom.pdf")));
        CHECK(r.ok && qdfOf(P(QStringLiteral("dau-custom.pdf"))).count("(CHI TRANG 2) Tj") == 1, "lớp phủ tùy vị trí đúng trang");
        custom.xPercent = 101;
        CHECK(!stamp({a, {}}, custom, P(QStringLiteral("dau-bad-pos.pdf"))).ok && !QFileInfo::exists(P(QStringLiteral("dau-bad-pos.pdf"))), "từ chối vị trí ngoài phạm vi");
        CHECK(readFile(a) == aBytes, "lớp phủ tùy vị trí giữ nguồn");
        CHECK(validateOcrRange(1, 1, 1).isEmpty(), "OCR khoảng một trang");
        CHECK(validateOcrRange(2, 4, 6).isEmpty(), "OCR khoảng nhiều trang");
        CHECK(!validateOcrRange(0, 1, 6).isEmpty() && !validateOcrRange(4, 2, 6).isEmpty() && !validateOcrRange(1, 7, 6).isEmpty(), "OCR từ chối khoảng không hợp lệ");
        CHECK(validateOcrRange(1, kOcrMaxPages, kOcrMaxPages).isEmpty() && !validateOcrRange(1, kOcrMaxPages+1, kOcrMaxPages+1).isEmpty(), "OCR giới hạn số trang mỗi lượt");
        CHECK(!recognizeImage(pngA, QStringLiteral("invalid")).ok, "OCR từ chối ngôn ngữ không hỗ trợ");
        CHECK(!recognizeImage(P(QStringLiteral("not-exist.png")), QStringLiteral("eng")).ok, "OCR từ chối ảnh không tồn tại");
        StampOptions si;
        si.imagePath = pngA;
        si.pos = Position::BottomRight;
        si.widthPercent = 20;
        r = stamp({a, {}}, si, P(QStringLiteral("dau-anh.pdf")));
        const QByteArray qi = r.ok ? qdfOf(P(QStringLiteral("dau-anh.pdf"))) : QByteArray();
        CHECK(r.ok && info(P(QStringLiteral("dau-anh.pdf"))).pages == 3 && qi.contains("/SMask"), "đóng dấu ảnh PNG trong suốt: giữ kênh trong suốt (SMask)");
        si.imagePath = jpg;
        r = stamp({a, {}}, si, P(QStringLiteral("dau-jpg.pdf")));
        CHECK(r.ok && readFile(P(QStringLiteral("dau-jpg.pdf"))).contains(jpgBytes), "đóng dấu ảnh JPEG: nhúng nguyên bản từng byte");
        si.imagePath = P(QStringLiteral("khong-co.png"));
        CHECK(!stamp({a, {}}, si, P(QStringLiteral("dau-x.pdf"))).ok, "đóng dấu: ảnh không tồn tại bị từ chối");
        si.imagePath = a;
        CHECK(!stamp({a, {}}, si, P(QStringLiteral("dau-y.pdf"))).ok, "đóng dấu: tệp không phải ảnh bị từ chối");
    }

    // ======== Ảnh -> PDF ========
    {
        ImageOptions io;
        r = imagesToPdf({png, pngA, jpg}, io, P(QStringLiteral("tu-anh.pdf")));
        CHECK(r.ok && info(P(QStringLiteral("tu-anh.pdf"))).pages == 3, "ảnh -> PDF: 3 ảnh thành 3 trang");
        const QByteArray out = readFile(P(QStringLiteral("tu-anh.pdf")));
        CHECK(out.contains(jpgBytes), "ảnh -> PDF: JPEG được nhúng nguyên bản từng byte");
        const QByteArray qd = qdfOf(P(QStringLiteral("tu-anh.pdf")));
        CHECK(qd.contains("/DCTDecode") && qd.contains("/SMask"), "ảnh -> PDF: có DCTDecode (JPEG) và SMask (PNG trong suốt)");
        CHECK(qd.contains("19.2") && qd.contains("14.4"), "ảnh -> PDF: PNG 40x30 ở 150 dpi cho trang 19.2 x 14.4 pt");
        CHECK(readFile(png) == pngBytes && readFile(jpg) == jpgBytes, "ảnh -> PDF: ảnh nguồn giữ nguyên từng byte");
        r = imagesToPdf({png}, io, P(QStringLiteral("tu-anh.pdf")));
        CHECK(!r.ok, "ảnh -> PDF: từ chối khi đích đã tồn tại");
        r = imagesToPdf({png}, io, png, true);
        CHECK(!r.ok && readFile(png) == pngBytes, "ảnh -> PDF: không được ghi đè lên chính ảnh nguồn");
        CHECK(!imagesToPdf({}, io, P(QStringLiteral("trong.pdf"))).ok, "ảnh -> PDF: danh sách rỗng bị từ chối");
        CHECK(!imagesToPdf({a}, io, P(QStringLiteral("khong-phai-anh.pdf"))).ok && !QFileInfo::exists(P(QStringLiteral("khong-phai-anh.pdf"))),
              "ảnh -> PDF: tệp không phải ảnh bị từ chối, không tạo tệp");
        CHECK(!imagesToPdf({png, P(QStringLiteral("khong-co.png"))}, io, P(QStringLiteral("mot-hong.pdf"))).ok && !QFileInfo::exists(P(QStringLiteral("mot-hong.pdf"))),
              "ảnh -> PDF: một ảnh lỗi thì hủy cả lô, không tạo tệp dở");
        r = imagesToPdf({jpg6}, io, P(QStringLiteral("exif6.pdf")));
        CHECK(r.ok && readFile(P(QStringLiteral("exif6.pdf"))).contains("/Rotate 90"), "ảnh -> PDF: EXIF hướng 6 thành trang xoay 90 độ");
        ImageOptions a4;
        a4.fitA4 = true;
        r = imagesToPdf({pngP, png}, a4, P(QStringLiteral("a4.pdf")));
        const QByteArray q4 = r.ok ? qdfOf(P(QStringLiteral("a4.pdf"))) : QByteArray();
        CHECK(r.ok && info(P(QStringLiteral("a4.pdf"))).pages == 2 && q4.contains("595.276") && q4.contains("841.89"), "ảnh -> PDF A4: trang A4 (ảnh dọc và ảnh ngang)");
        ImageOptions bad;
        bad.dpi = 5;
        CHECK(!imagesToPdf({png}, bad, P(QStringLiteral("dpi.pdf"))).ok, "ảnh -> PDF: dpi ngoài khoảng bị từ chối");
        // PDF tạo ra phải đọc lại được bằng các công cụ khác của chương trình
        r = extract({P(QStringLiteral("tu-anh.pdf")), {}}, QStringLiteral("1-2"), P(QStringLiteral("tu-anh-tach.pdf")));
        CHECK(r.ok && info(P(QStringLiteral("tu-anh-tach.pdf"))).pages == 2, "ảnh -> PDF: kết quả tách trang được bằng công cụ khác");
    }

    // ======== Trang trắng ========
    {
        const QString bl = P(QStringLiteral("trang-trang.pdf"));
        const QList<PageSpec> specs = {
            {"BT /F1 12 Tf 72 720 Td (Co chu) Tj ET", nullptr},  // 0: có chữ
            {" ", nullptr},                                        // 1: nội dung rỗng
            {"q Q", nullptr},                                      // 2: chỉ trạng thái đồ họa
            {"1 1 1 rg 0 0 100 100 re f", nullptr},                // 3: ô tô nền trắng (KHÔNG phát hiện, đúng như ghi chú)
            {" ", "/Annots [ << /Type /Annot /Subtype /Text /Rect [10 10 20 20] /Contents (ghi chu) >> ]"},  // 4: chỉ có chú thích
            {nullptr, nullptr},                                    // 5: không có /Contents
            {"% chu thich (khong ve) \n BT /F1 12 Tf (Bo qua) ET", nullptr},  // 6: chỉ có BT/ET và chú thích: không vẽ gì
        };
        writeFile(bl, makeCustomPdf(specs));
        const QByteArray blBytes = readFile(bl);
        CHECK(info(bl).ok && info(bl).pages == 7, "tạo PDF thử có trang trắng (7 trang)");
        const BlankReport br = findBlankPages({bl, {}});
        CHECK(br.ok && br.blank == (QList<int>{1, 2, 5, 6}), "trang trắng: nhận ra trang 2, 3, 6, 7 (không nhận trang có chữ, ô tô nền, chú thích)");
        CHECK(!br.notes.isEmpty(), "trang trắng: báo kèm giới hạn của phép kiểm tra");
        CHECK(br.sourceSha256.size()==32,"blank preview stores full SHA256");
        // Same page count, same blank indexes, same byte length, different content.
        QByteArray changedBytes=blBytes;
        changedBytes.replace("Co chu","Co so ");
        const auto changed=P(QStringLiteral("blank-changed-source.pdf"));
        writeFile(changed,changedBytes);
        const auto changedReport=findBlankPages({changed,{}});
        CHECK(changedBytes.size()==blBytes.size()&&changedBytes!=blBytes&&changedReport.ok&&
              changedReport.pages==br.pages&&changedReport.blank==br.blank&&changedReport.sourceSha256!=br.sourceSha256,
              "changed source retains same page topology and size");
        const auto staleContent=P(QStringLiteral("blank-stale-content.pdf"));
        CHECK(!removeBlankPages({changed,{}},staleContent,false,&br).ok&&!QFileInfo::exists(staleContent),
              "blank removal rejects changed source even when blank indexes match");
        CHECK(readFile(changed)==changedBytes&&readFile(bl)==blBytes,"stale preview rejection preserves both sources");
        BlankReport unverified=br;unverified.sourceSha256.clear();
        CHECK(!removeBlankPages({bl,{}},staleContent,false,&unverified).ok&&!QFileInfo::exists(staleContent),
              "blank removal rejects confirmed preview without source identity");
        const BlankReport none = findBlankPages({a, {}});
        CHECK(none.ok && none.blank.isEmpty(), "trang trắng: tệp không có trang trắng cho danh sách rỗng");
        BlankReport wrong=br;wrong.blank.removeLast();
        const auto stale=P(QStringLiteral("blank-stale-preview.pdf"));
        CHECK(!removeBlankPages({bl,{}},stale,false,&wrong).ok&&!QFileInfo::exists(stale),
              "blank removal rejects changed confirmed page set");
        wrong=br;++wrong.pages;
        CHECK(!removeBlankPages({bl,{}},stale,false,&wrong).ok&&!QFileInfo::exists(stale),
              "blank removal rejects changed confirmed page count");
        r = removeBlankPages({bl, {}}, P(QStringLiteral("het-trang-trang.pdf")),false,&br);
        CHECK(r.ok && info(P(QStringLiteral("het-trang-trang.pdf"))).pages == 3, "bỏ trang trắng: còn 3 trang (7 trừ 4)");
        CHECK(readFile(bl) == blBytes, "bỏ trang trắng: tệp nguồn giữ nguyên từng byte");
        r = removeBlankPages({a, {}}, P(QStringLiteral("khong-bo.pdf")));
        CHECK(!r.ok && !QFileInfo::exists(P(QStringLiteral("khong-bo.pdf"))), "bỏ trang trắng: không có trang trắng thì không tạo tệp");
        const QString allBlank = P(QStringLiteral("toan-trang.pdf"));
        writeFile(allBlank, makeCustomPdf({{" ", nullptr}, {nullptr, nullptr}}));
        CHECK(!removeBlankPages({allBlank, {}}, P(QStringLiteral("rong.pdf"))).ok && !QFileInfo::exists(P(QStringLiteral("rong.pdf"))),
              "bỏ trang trắng: mọi trang đều trắng thì từ chối, không tạo tệp rỗng");
        const BlankReport be = findBlankPages({enc, {}});
        CHECK(!be.ok && be.needPassword, "trang trắng: tệp mật khẩu thiếu mật khẩu báo cần mật khẩu");
        const BlankReport be2 = findBlankPages({enc, QStringLiteral("1234")});
        CHECK(be2.ok && be2.blank.isEmpty(), "trang trắng: tệp mật khẩu với mật khẩu đúng đọc được");
    }

    {
        const auto target=P(QStringLiteral("note.pdf"));
        const auto text=QStringLiteral("Ghi chú tiếng Việt");
        const auto note=addTextNote({a,{}},2,90,10,text,target);
        CHECK(note.ok&&info(target).pages==3&&readFile(a)==aBytes,"real annotation keeps page count and source");
        if(note.ok){
            QProcess p;p.start(findQpdf(),{QStringLiteral("--json=2"),QStringLiteral("--json-key=qpdf"),target});
            p.waitForFinished(30000);const auto json=p.readAllStandardOutput();
            CHECK(p.exitCode()==0&&json.contains("/Text")&&json.contains(text.toUtf8()),"annotation contains real Unicode /Text contents");
        }
        CHECK(!addTextNote({a,{}},99,50,50,text,P("bad-note.pdf")).ok&&!QFileInfo::exists(P("bad-note.pdf")),"invalid note page rejected");
        const auto clicked=P("clicked-note.pdf");
        CHECK(addTextNote({a,{}},1,50,50,text,clicked,fingerprint(a),true).ok&&
              info(clicked).pages==3&&readFile(a)==aBytes,"direct click creates real annotation and preserves source");
        const auto stale=P("stale-note.pdf");
        CHECK(!addTextNote({a,{}},1,50,50,text,stale,QByteArray(32,'x'),true).ok&&
              !addTextNote({a,{}},1,50,50,text,stale,{},true).ok&&!QFileInfo::exists(stale),
              "direct annotation rejects missing or stale source fingerprint");
        const QList<QRectF> marks{QRectF(.1,.1,.2,.03),QRectF(.1,.16,.25,.03)};
        const auto marked=P("highlight.pdf"),underlined=P("underline.pdf");
        CHECK(addTextMarkup({a,{}},1,marks,MarkupKind::Highlight,fingerprint(a),marked).ok&&
              info(marked).pages==3&&qdfOf(marked).contains("/Highlight")&&qdfOf(marked).contains("/QuadPoints"),
              "real multi-line highlight annotation");
        CHECK(addTextMarkup({marked,{}},1,marks,MarkupKind::Underline,fingerprint(marked),underlined).ok&&
              qdfOf(underlined).contains("/Underline")&&qdfOf(underlined).contains("/Highlight")&&readFile(a)==aBytes,
              "underline preserves existing annotation and original");
        const auto badMark=P("bad-mark.pdf");
        CHECK(!addTextMarkup({a,{}},1,{QRectF(.9,.9,.2,.2)},MarkupKind::Highlight,fingerprint(a),badMark).ok&&
              !addTextMarkup({a,{}},1,marks,MarkupKind::Underline,QByteArray(32,'x'),badMark).ok&&
              !QFileInfo::exists(badMark),"reject out-of-page and stale markup");
        CHECK(!fillTextField({a,{}},"Name","Test",P("no-form.pdf")).ok&&!QFileInfo::exists(P("no-form.pdf")),"no form does not publish result");
        // Real single-widget text form with standard Helvetica resources.
        QByteArray bytes="%PDF-1.4\n";QList<int> offsets;
        auto obj=[&](const QByteArray& body){offsets<<bytes.size();bytes+=QByteArray::number(offsets.size())+" 0 obj\n"+body+"\nendobj\n";};
        obj("<< /Type /Catalog /Pages 2 0 R /AcroForm << /Fields [4 0 R] /DA (/Helv 12 Tf 0 g) /DR << /Font << /Helv 5 0 R >> >> >> >>");
        obj("<< /Type /Pages /Count 1 /Kids [3 0 R] >>");
        obj("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Annots [4 0 R] >>");
        obj("<< /Type /Annot /Subtype /Widget /FT /Tx /T (Name) /V (Old) /Rect [50 600 250 630] /P 3 0 R /DA (/Helv 12 Tf 0 g) >>");
        obj("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
        const int xref=bytes.size();bytes+="xref\n0 6\n0000000000 65535 f \n";
        for(int n:offsets){char line[32];std::snprintf(line,sizeof line,"%010d 00000 n \n",n);bytes+=line;}
        bytes+="trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n"+QByteArray::number(xref)+"\n%%EOF\n";
        const auto source=P("simple-form.pdf"),filled=P("filled-form.pdf");writeFile(source,bytes);
        const auto fields=textFormFields({source,{}});
        CHECK(fields.ok&&fields.names==QStringList{"Name"}&&fields.values==QStringList{"Old"},"read actual AcroForm field");
        const auto result=fillTextField({source,{}},"Name","New value",filled);
        CHECK(result.ok&&readFile(source)==bytes,"fill form without changing original");
        if(result.ok){const auto re=textFormFields({filled,{}});CHECK(re.ok&&re.values==QStringList{"New value"},"read filled value after reopening");CHECK(qdfOf(filled).contains("/AP"),"filled form has widget appearance");}
        const auto vn=P("filled-form-vietnamese.pdf");
        const auto vnValue=QStringLiteral("Nguyễn Thị Hồng");
        const auto vnResult=fillTextField({source,{}},"Name",vnValue,vn);
        if(!vnResult.ok)std::cerr<<vnResult.error.toStdString()<<'\n';
        CHECK(vnResult.ok&&readFile(source)==bytes,"fill Vietnamese value in real form");
        if(vnResult.ok){
            const auto reopened=textFormFields({vn,{}});
            const auto qdf=qdfOf(vn);
            CHECK(reopened.ok&&reopened.values==QStringList{vnValue}&&qdf.contains("/AP")&&qdf.contains("/Subtype /Form")&&
                  qdf.contains(" c\n"),"Unicode value and vector glyph appearance persist");
            const auto vnNext=P("filled-form-vietnamese-next.pdf");
            CHECK(fillTextField({vn,{}},"Name",QStringLiteral("Trần Văn An"),vnNext).ok&&
                  textFormFields({vnNext,{}}).values==QStringList{QStringLiteral("Trần Văn An")},
                  "re-edit a saved Unicode form");
        }
        CHECK(!fillTextField({source,{}},"Name",QStringLiteral("Dòng\nkhác"),P("form-multiline.pdf")).ok,"reject multiline value");
    }
    if(pdfedit::available()){
        const auto source=P("native-edit-source.pdf"),dest=P("native-edited.pdf");
        const QByteArray original=makePdf(2,QStringLiteral("ORIGINAL"));
        writeFile(source,original);
        const auto png=P("native-insert.png"),withImage=P("native-insert.pdf");
        QImage solid(80,40,QImage::Format_ARGB32);solid.fill(QColor(15,160,40));
        CHECK(solid.save(png),"create native image insertion fixture");
        const auto imageResult=pdfedit::insertImage(source,2,png,QPointF(.5,.5),25,fingerprint(source),withImage);
        if(!imageResult.ok)std::cerr<<imageResult.error.toStdString()<<'\n';
        CHECK(imageResult.ok&&info(withImage).pages==2&&qdfOf(withImage).contains("/Subtype /Image")&&
              readFile(source)==original,"insert real image object without replacing page text or source");
        if(imageResult.ok){
            const auto moved=P("native-moved.pdf");const auto beforeMove=readFile(withImage);
            const auto identity=fingerprint(withImage);
            const auto picked=pdfedit::inspectImageAt(withImage,2,QPointF(.5,.5),identity);
            CHECK(picked.error.isEmpty()&&qAbs(picked.bounds.width()-.25)<.001&&
                  picked.bounds.contains(QPointF(.5,.5)),"Native image selection returns actual object geometry");
            CHECK(!pdfedit::inspectImageAt(withImage,2,QPointF(.01,.01),identity).error.isEmpty()&&
                  !pdfedit::inspectImageAt(withImage,2,QPointF(.5,.5),QByteArray(32,'x')).error.isEmpty(),
                  "Image selection rejects empty space and stale source");
            if(!picked.bounds.isEmpty()){
                const auto shifted=pdfedit::imageGestureBounds(picked.bounds,QPointF(2,-2),false);
                const auto resized=pdfedit::imageGestureBounds(picked.bounds,QPointF(.1,0),true);
                CHECK(qAbs(shifted.right()-1)<.000001&&qAbs(shifted.top())<.000001&&
                      shifted.size()==picked.bounds.size(),"Drag clamps to page edges without changing dimensions");
                CHECK(resized.width()>picked.bounds.width()&&
                      qAbs(resized.width()/resized.height()-picked.bounds.width()/picked.bounds.height())<.000001,
                      "Resize handle preserves original aspect ratio");
                const auto gestureFile=P("native-gesture.pdf");
                const auto result=pdfedit::moveImage(withImage,2,picked.bounds.center(),resized.center(),resized.width()*100,identity,gestureFile);
                const auto verified=pdfedit::inspectImageAt(gestureFile,2,resized.center(),fingerprint(gestureFile));
                CHECK(result.ok&&verified.error.isEmpty()&&qAbs(verified.bounds.width()-resized.width())<.001&&
                      qAbs(verified.bounds.height()-resized.height())<.001&&readFile(withImage)==beforeMove,
                      "Canvas resize geometry persists as actual PDF image object");
                const auto mixedFile=P("native-mixed-ram.pdf");
                pdfedit::ObjectChanges mixed;
                mixed.text.append({1,"ORIGINAL 1","REPLACED 1",std::nullopt});
                mixed.images.append({2,picked.bounds.center(),resized});
                pdfedit::PreviewSource cached;
                QString cacheError;
                CHECK(cached.load(withImage,identity,&cacheError)&&cached.matches(withImage,identity),
                      "Load immutable SHA-verified PDF bytes once");
                const auto nativeText=cached.inspectText(1);
                const auto nativeImage=cached.inspectImage(2,picked.bounds.center());
                CHECK(nativeText.error.isEmpty()&&nativeText.objects.size()==1&&nativeText.objects.first().text=="ORIGINAL 1"&&
                      nativeImage.error.isEmpty()&&nativeImage.bounds==picked.bounds,
                      "Retained native document reuses original text and image geometry");
                {
                    pdfedit::PreviewSource another=cached;
                    cached.clear();
                    CHECK(another.inspectText(1).objects.size()==1&&another.inspectImage(2,picked.bounds.center()).error.isEmpty(),
                          "Shared immutable native document survives clearing another owner");
                    cached=another;
                }
                const auto firstPreview=cached.render(mixed,1,QSize(595,842));
                const auto secondPreview=cached.render(mixed,2,QSize(595,842));
                CHECK(firstPreview.error.isEmpty()&&secondPreview.error.isEmpty()&&
                      !firstPreview.image.isNull()&&!secondPreview.image.isNull()&&
                      !QFileInfo::exists(mixedFile)&&readFile(withImage)==beforeMove,
                      "Render mixed text and image edits in RAM without writing PDF");
                const QSize rasterSize(595,842);
                const QRect clip=QRectF(resized.x()*rasterSize.width(),resized.y()*rasterSize.height(),
                    resized.width()*rasterSize.width(),resized.height()*rasterSize.height()).toAlignedRect()
                    .adjusted(-8,-8,8,8).intersected(QRect(QPoint(),rasterSize));
                const auto clipped=cached.renderRegion(mixed,2,rasterSize,clip);
                CHECK(clipped.error.isEmpty()&&clipped.image.size()==clip.size()&&
                      clipped.image==secondPreview.image.copy(clip),
                      "Clipped PDFium render equals full raster at identical page scale");
                CHECK(cached.draftStats().builds==1&&cached.draftStats().hits==2,
                      "One validated parsed draft serves both pages and clipped render");
                CHECK(!cached.renderRegion(mixed,2,rasterSize,QRect(-1,0,30,30)).error.isEmpty(),
                      "Reject out-of-page dirty render");
                const auto nextBounds=pdfedit::imageGestureBounds(resized,QPointF(.025,.03),false);
                auto next=mixed;next.images[0].bounds=nextBounds;
                const auto fullNext=cached.render(next,2,rasterSize);
                const auto unionRect=resized.united(nextBounds);
                const QRect dirty=QRectF(unionRect.x()*rasterSize.width(),unionRect.y()*rasterSize.height(),
                    unionRect.width()*rasterSize.width(),unionRect.height()*rasterSize.height()).toAlignedRect()
                    .adjusted(-8,-8,8,8).intersected(QRect(QPoint(),rasterSize));
                const auto patch=cached.renderRegion(next,2,rasterSize,dirty);
                CHECK(cached.draftStats().builds==1&&cached.draftStats().updates==1&&cached.draftStats().hits==3,
                      "Repeated image gesture changes native matrix without reopening document");
                const auto rebuilt=pdfedit::previewPageObjects(withImage,next,2,rasterSize,identity);
                CHECK(rebuilt.error.isEmpty()&&rebuilt.image==fullNext.image,
                      "Incremental image matrix rendering matches independent source rebuild");
                if(!secondPreview.image.isNull()&&!patch.image.isNull()){
                    auto composed=secondPreview.image.copy();
                    QPainter painter(&composed);
                    painter.setCompositionMode(QPainter::CompositionMode_Source);
                    painter.drawImage(dirty.topLeft(),patch.image);painter.end();
                    CHECK(fullNext.error.isEmpty()&&composed==fullNext.image,
                          "Dirty image gesture composition matches entire native page");
                }else CHECK(false,"Render both full and dirty image preview");

                auto badDraft=next;badDraft.images[0].bounds.setHeight(nextBounds.height()*.5);
                const auto rejectedDraft=cached.render(badDraft,2,rasterSize);
                CHECK(!rejectedDraft.error.isEmpty()&&cached.draftStats().builds==1&&cached.draftStats().updates==1,
                      "Failed draft validation preserves previous retained document");
                const auto again=cached.render(next,2,rasterSize);
                CHECK(again.error.isEmpty()&&again.image==fullNext.image&&cached.draftStats().hits==4,
                      "Valid previous draft remains reusable after rejected mutation");
                const auto back=cached.render(mixed,2,rasterSize);
                CHECK(back.error.isEmpty()&&back.image==secondPreview.image&&cached.draftStats().builds==1&&cached.draftStats().updates==2,
                      "Undo image transform updates retained native object without reopening PDF");
                auto nextText=mixed;nextText.text[0].newText="UPDATED 1";
                const auto oldTextBounds=cached.textBounds(mixed,1,mixed.text[0]);
                CHECK(!oldTextBounds.isEmpty()&&cached.textBounds(nextText,1,nextText.text[0]).isEmpty(),
                      "Native glyph bounds require exact retained draft identity");
                const auto updatedText=cached.render(nextText,1,rasterSize);
                const auto rebuiltText=pdfedit::previewPageObjects(withImage,nextText,1,rasterSize,identity);
                CHECK(updatedText.error.isEmpty()&&rebuiltText.error.isEmpty()&&updatedText.image==rebuiltText.image&&
                      cached.draftStats().builds==1&&cached.draftStats().updates==3,
                      "Repeated text edit mutates retained native text object and matches fresh rebuild");
                const auto newTextBounds=cached.textBounds(nextText,1,nextText.text[0]);
                CHECK(!newTextBounds.isEmpty(),"Changed glyph bounds available from retained native PDF");
                if(!oldTextBounds.isEmpty()&&!newTextBounds.isEmpty()){
                    const auto united=oldTextBounds.united(newTextBounds);
                    const auto dirtyText=QRectF(united.x()*rasterSize.width(),united.y()*rasterSize.height(),
                        united.width()*rasterSize.width(),united.height()*rasterSize.height()).toAlignedRect()
                        .adjusted(-12,-12,12,12).intersected(QRect(QPoint(),rasterSize));
                    const auto part=cached.renderRegion(nextText,1,rasterSize,dirtyText);
                    auto composed=firstPreview.image.copy();
                    QPainter painter(&composed);painter.setCompositionMode(QPainter::CompositionMode_Source);
                    painter.drawImage(dirtyText.topLeft(),part.image);painter.end();
                    CHECK(part.error.isEmpty()&&composed==updatedText.image,
                          "Native glyph dirty region matches independent whole-page text render");
                }else CHECK(false,"Native before and after text bounds exist");
                const auto textUndo=cached.render(mixed,1,rasterSize);
                CHECK(textUndo.error.isEmpty()&&textUndo.image==firstPreview.image&&
                      cached.draftStats().builds==1&&cached.draftStats().updates==4,
                      "Undo native text mutation restores original draft pixels without reopening PDF");
                CHECK(cached.inspectText(1).objects.first().text=="ORIGINAL 1"&&readFile(withImage)==beforeMove,
                      "Retained text mutations do not alter immutable native source");
                pdfedit::ObjectChanges colored;
                colored.text.append({1,"ORIGINAL 1","ORIGINAL 1",std::nullopt,QColor(220,25,30)});
                const auto colorPreview=cached.render(colored,1,rasterSize);
                const auto plainPreview=pdfedit::previewPageObjects(withImage,{},1,rasterSize,identity);
                CHECK(colorPreview.error.isEmpty()&&plainPreview.error.isEmpty()&&colorPreview.image!=plainPreview.image,
                      "Native PDF fill color changes glyph pixels without changing text");
                const auto colorFile=P("native-colored-text.pdf");
                const auto colorExport=pdfedit::replacePageObjects(withImage,colored,colorFile,identity);
                CHECK(colorExport.ok&&readFile(withImage)==beforeMove,
                      "Export native text fill color without modifying original PDF");
                if(colorExport.ok){
                    const auto sha=fingerprint(colorFile);
                    const auto inventory=pdfedit::inspectTextObjects(colorFile,1,sha);
                    const auto reopened=pdfedit::previewPageObjects(colorFile,{},1,rasterSize,sha);
                    CHECK(inventory.error.isEmpty()&&inventory.objects.size()==1&&inventory.objects[0].text=="ORIGINAL 1"&&
                          reopened.error.isEmpty()&&reopened.image==colorPreview.image,
                          "Reopened native colored text preserves content and preview pixels");
                }
                CHECK(cached.render({},1,rasterSize).image==plainPreview.image,
                      "Undo color-only native edit restores original text pixels");
                auto sized=colored;sized.text[0].fillColor={};sized.text[0].scale=1.5;
                const auto originalInventory=cached.inspectText(1);
                const auto sizePreview=cached.render(sized,1,rasterSize);
                const auto scaledBounds=cached.textBounds(sized,1,sized.text[0]);
                CHECK(sizePreview.error.isEmpty()&&!scaledBounds.isEmpty()&&
                      !originalInventory.objects.isEmpty()&&scaledBounds.width()>originalInventory.objects.first().bounds.width()*1.4&&
                      scaledBounds.height()>originalInventory.objects.first().bounds.height()*1.4&&sizePreview.image!=plainPreview.image,
                      "Native PDF text size changes actual glyph geometry");
                const auto sizeFile=P("native-sized-text.pdf");
                const auto sizeExport=pdfedit::replacePageObjects(withImage,sized,sizeFile,identity);
                CHECK(sizeExport.ok&&readFile(withImage)==beforeMove,"Export native PDF text size with unchanged original");
                if(sizeExport.ok){
                    const auto sha=fingerprint(sizeFile);
                    const auto resizedText=pdfedit::inspectTextObjects(sizeFile,1,sha);
                    const auto reopened=pdfedit::previewPageObjects(sizeFile,{},1,rasterSize,sha);
                    CHECK(resizedText.error.isEmpty()&&resizedText.objects.size()==1&&resizedText.objects.first().text=="ORIGINAL 1"&&
                          reopened.error.isEmpty()&&reopened.image==sizePreview.image,
                          "Reopened PDF preserves scaled native text content and pixels");
                }
                auto excessive=sized;excessive.text[0].scale=3.;
                CHECK(!cached.render(excessive,1,rasterSize).error.isEmpty(),"Reject unsupported native text scale");
                CHECK(cached.render({},1,rasterSize).image==plainPreview.image,"Undo native text size restores original pixels");
                const auto output=pdfedit::replacePageObjects(withImage,mixed,mixedFile,identity);
                CHECK(output.ok&&info(mixedFile).pages==2&&readFile(withImage)==beforeMove,
                      "Mixed text and image edits persist together in one verified export");
                if(output.ok){
                    const auto hash=fingerprint(mixedFile);
                    const auto words=pdfedit::inspectTextObjects(mixedFile,1,hash);
                    const auto image=pdfedit::inspectImageAt(mixedFile,2,resized.center(),hash);
                    CHECK(words.error.isEmpty()&&words.objects.size()==1&&words.objects.first().text=="REPLACED 1"&&
                          image.error.isEmpty()&&qAbs(image.bounds.width()-resized.width())<.001,
                          "Reopened mixed PDF retains changed text and actual resized image");
                }
                auto deleted=mixed;deleted.images.clear();
                deleted.deletedImages.append({2,picked.bounds.center()});
                const auto erasedPreview=cached.render(deleted,2,rasterSize);
                const auto originalBlank=pdfedit::previewPageObjects(source,{},2,rasterSize,fingerprint(source));
                CHECK(erasedPreview.error.isEmpty()&&originalBlank.error.isEmpty()&&
                      erasedPreview.image==originalBlank.image&&readFile(withImage)==beforeMove,
                      "Native RAM image deletion renders original page without image");
                const auto restoredPreview=cached.render(mixed,2,rasterSize);
                CHECK(restoredPreview.error.isEmpty()&&restoredPreview.image==secondPreview.image,
                      "Undo native image deletion restores moved image");
                const auto erasedFile=P("native-mixed-deleted.pdf");
                const auto erased=pdfedit::replacePageObjects(withImage,deleted,erasedFile,identity);
                CHECK(erased.ok&&info(erasedFile).pages==2&&readFile(withImage)==beforeMove,
                      "Mixed text and native image deletion exports in one verified batch");
                if(erased.ok){
                    const auto erasedHash=fingerprint(erasedFile);
                    CHECK(!pdfedit::inspectImageAt(erasedFile,2,picked.bounds.center(),erasedHash).error.isEmpty(),
                          "Reopened PDF contains no deleted image object");
                }
                auto conflict=mixed;conflict.deletedImages=deleted.deletedImages;
                CHECK(!pdfedit::replacePageObjects(withImage,conflict,P("native-delete-conflict.pdf"),identity).ok&&
                      !QFileInfo::exists(P("native-delete-conflict.pdf")),
                      "Reject simultaneous move and deletion of the same original image");
                const auto assetPath=P("ram-asset-source.png");
                QImage assetImage(60,90,QImage::Format_ARGB32);assetImage.fill(QColor(15,40,210));
                CHECK(assetImage.save(assetPath),"Create RAM image asset fixture");
                QString assetError;
                const auto pixels=pdfedit::loadImagePixels(assetPath,&assetError);
                CHECK(!pixels.isNull()&&assetError.isEmpty()&&QFile::remove(assetPath),
                      "Own decoded image pixels independently of deleted source file");
                auto assetDraft=mixed;assetDraft.images.clear();
                assetDraft.assets.append({1,std::nullopt,QPointF(.6,.6),20,pixels});
                assetDraft.assets.append({2,picked.bounds.center(),picked.bounds.center(),30,pixels});
                const auto insertedPreview=cached.render(assetDraft,1,rasterSize);
                const auto replacedPreview=cached.render(assetDraft,2,rasterSize);
                CHECK(insertedPreview.error.isEmpty()&&replacedPreview.error.isEmpty()&&
                      !insertedPreview.image.isNull()&&!replacedPreview.image.isNull()&&readFile(withImage)==beforeMove,
                      "Render inserted and replaced image assets from RAM after external image deletion");
                const auto assetFile=P("native-mixed-assets.pdf");
                const auto assetsSaved=pdfedit::replacePageObjects(withImage,assetDraft,assetFile,identity);
                CHECK(assetsSaved.ok&&info(assetFile).pages==2&&readFile(withImage)==beforeMove,
                      "Insert and replace native images together with text in one PDF export");
                if(assetsSaved.ok){
                    const auto assetHash=fingerprint(assetFile);
                    CHECK(pdfedit::inspectImageAt(assetFile,1,QPointF(.6,.6),assetHash).error.isEmpty()&&
                          pdfedit::inspectImageAt(assetFile,2,picked.bounds.center(),assetHash).error.isEmpty(),
                          "Reopened PDF retains inserted and replacement image objects");
                    const auto actual1=pdfedit::previewPageObjects(assetFile,{},1,rasterSize,assetHash);
                    const auto actual2=pdfedit::previewPageObjects(assetFile,{},2,rasterSize,assetHash);
                    CHECK(actual1.error.isEmpty()&&actual2.error.isEmpty()&&actual1.image==insertedPreview.image&&actual2.image==replacedPreview.image,
                          "Saved RAM asset pages match native draft render pixel for pixel");
                }
                const auto insertedBounds=cached.assetBounds(assetDraft.assets[0]);
                const auto replacementBounds=cached.assetBounds(assetDraft.assets[1]);
                CHECK(!insertedBounds.isEmpty()&&!replacementBounds.isEmpty(),
                      "Resolve inserted and replacement image geometry before drag");
                if(!insertedBounds.isEmpty()&&!replacementBounds.isEmpty()){
                    auto transformed=assetDraft;
                    transformed.assets[0].overrideBounds=pdfedit::imageGestureBounds(insertedBounds,QPointF(-.15,.12),false);
                    transformed.assets[1].overrideBounds=pdfedit::imageGestureBounds(replacementBounds,QPointF(.05,0),true);
                    const auto movedAsset=cached.render(transformed,1,rasterSize);
                    const auto resizedAsset=cached.render(transformed,2,rasterSize);
                    CHECK(movedAsset.error.isEmpty()&&resizedAsset.error.isEmpty()&&
                          movedAsset.image!=insertedPreview.image&&resizedAsset.image!=replacedPreview.image,
                          "Move inserted image and resize replacement directly in same draft");
                    const auto transformedFile=P("native-transformed-assets.pdf");
                    const auto saved=pdfedit::replacePageObjects(withImage,transformed,transformedFile,identity);
                    CHECK(saved.ok&&readFile(withImage)==beforeMove,
                          "Save transformed RAM assets without changing source");
                    if(saved.ok){
                        const auto sha=fingerprint(transformedFile);
                        const auto first=pdfedit::inspectImageAt(transformedFile,1,transformed.assets[0].overrideBounds.center(),sha);
                        const auto second=pdfedit::inspectImageAt(transformedFile,2,transformed.assets[1].overrideBounds.center(),sha);
                        CHECK(first.error.isEmpty()&&second.error.isEmpty()&&
                              qAbs(first.bounds.width()-transformed.assets[0].overrideBounds.width())<.001&&
                              qAbs(second.bounds.height()-transformed.assets[1].overrideBounds.height())<.001,
                              "Transformed asset geometry persists as native PDF image objects");
                    }
                    CHECK(cached.render(assetDraft,1,rasterSize).image==insertedPreview.image,
                          "Undo inserted image movement restores prior pixels");
                    // Removing an inserted asset erases its journal entry;
                    // removing a replacement converts it to source deletion.
                    auto removeAssets=transformed;
                    removeAssets.assets.clear();
                    removeAssets.deletedImages.append({2,picked.bounds.center()});
                    const auto cleanAssetPage=cached.render(removeAssets,1,rasterSize);
                    const auto cleanReplacementPage=cached.render(removeAssets,2,rasterSize);
                    CHECK(cleanAssetPage.error.isEmpty()&&cleanAssetPage.image==firstPreview.image&&
                          cleanReplacementPage.error.isEmpty()&&cleanReplacementPage.image==originalBlank.image,
                          "Delete newly inserted and replacement assets within one RAM journal");
                    CHECK(cached.render(transformed,1,rasterSize).image==movedAsset.image&&
                          cached.render(transformed,2,rasterSize).image==resizedAsset.image,
                          "Undo deleting RAM assets restores moved and resized native images");
                    auto replacedAgain=transformed;
                    QImage nextPixels(60,90,QImage::Format_ARGB32);nextPixels.fill(QColor(220,90,20));
                    replacedAgain.assets[0].pixels=nextPixels;
                    const auto recolored=cached.render(replacedAgain,1,rasterSize);
                    CHECK(recolored.error.isEmpty()&&recolored.image!=movedAsset.image&&
                          cached.assetBounds(replacedAgain.assets[0])==transformed.assets[0].overrideBounds,
                          "Replace newly inserted RAM image without losing its position or size");
                }
                auto assetConflict=assetDraft;assetConflict.deletedImages.append({2,picked.bounds.center()});
                CHECK(!pdfedit::replacePageObjects(withImage,assetConflict,P("native-asset-conflict.pdf"),identity).ok&&
                      !QFileInfo::exists(P("native-asset-conflict.pdf")),
                      "Reject simultaneous replacement and deletion of same image");
                auto invalid=mixed;
                invalid.images[0].bounds.setHeight(resized.height()*.5);
                CHECK(!pdfedit::replacePageObjects(withImage,invalid,P("native-mixed-invalid.pdf"),identity).ok&&
                      !QFileInfo::exists(P("native-mixed-invalid.pdf")),
                      "Invalid image transform rejects entire mixed PDF batch");
                CHECK(!cached.load(withImage,QByteArray(32,'x'),&cacheError)&&
                      !cached.matches(withImage,identity)&&!cached.render(mixed,1,QSize(595,842)).error.isEmpty(),
                      "Invalid source identity clears previous preview buffer");
            }
            const auto movedResult=pdfedit::moveImage(withImage,2,QPointF(.5,.5),QPointF(.75,.8),15,fingerprint(withImage),moved);
            if(!movedResult.ok)std::cerr<<movedResult.error.toStdString()<<'\n';
            CHECK(movedResult.ok&&info(moved).pages==2&&readFile(withImage)==beforeMove&&readFile(source)==original,
                "move and resize a native image while retaining previous versions");
            const auto replacementPng=P("native-replace.png"),replaced=P("native-replaced-image.pdf");
            QImage newImage(37,83,QImage::Format_ARGB32);newImage.fill(QColor(20,50,220));
            CHECK(newImage.save(replacementPng),"create different aspect ratio image fixture");
            const auto replacedResult=pdfedit::replaceImage(withImage,2,QPointF(.5,.5),replacementPng,fingerprint(withImage),replaced);
            if(!replacedResult.ok)std::cerr<<replacedResult.error.toStdString()<<'\n';
            CHECK(replacedResult.ok&&info(replaced).pages==2&&readFile(withImage)==beforeMove&&readFile(source)==original,
                "replace native image in its original layer with new pixel dimensions");
            const auto removed=P("native-removed.pdf");
            const auto removedResult=pdfedit::removeImage(withImage,2,QPointF(.5,.5),fingerprint(withImage),removed);
            if(!removedResult.ok)std::cerr<<removedResult.error.toStdString()<<'\n';
            CHECK(removedResult.ok&&info(removed).pages==2&&
                  readFile(withImage)==beforeMove&&readFile(source)==original,
                  "remove actual image object without altering other versions");
            const auto missed=P("native-missed.pdf");
            if(removedResult.ok)CHECK(!pdfedit::removeImage(removed,2,QPointF(.5,.5),fingerprint(removed),missed).ok&&
                  !QFile::exists(missed),"removed page object cannot be selected again");
            CHECK(!pdfedit::removeImage(withImage,2,QPointF(.01,.01),fingerprint(withImage),missed).ok&&
                  !QFile::exists(missed),"reject image removal outside an image");
            CHECK(!pdfedit::moveImage(withImage,2,QPointF(.01,.01),QPointF(.5,.5),0,fingerprint(withImage),missed).ok&&
                  !QFile::exists(missed),"reject click outside image");
        }
        const auto badImage=P("bad-image.pdf");
        CHECK(!pdfedit::insertImage(source,1,png,QPointF(1.5,.5),25,fingerprint(source),badImage).ok&&
              !pdfedit::insertImage(source,1,png,QPointF(.5,.5),25,QByteArray(32,'x'),badImage).ok&&
              !QFile::exists(badImage),"reject invalid and stale native image placement");
        const auto staleEdit=P("native-stale.pdf");
        CHECK(!pdfedit::replaceObject(source,1,"ORIGINAL 1","REPLACED 1",staleEdit,QByteArray(32,'x')).ok&&
              !QFile::exists(staleEdit),"stale text selection never publishes a changed PDF");
        const auto batchOutput=P("native-batch.pdf");
        const QVector<pdfedit::TextChange> batch{{1,"ORIGINAL 1","REPLACED 1",std::nullopt},
                                                 {2,"ORIGINAL 2","REPLACED 2",std::nullopt}};
        const auto beforeBatch=fingerprint(source);
        const auto preview=pdfedit::previewTextChanges(source,batch,1,QSize(595,842),beforeBatch);
        CHECK(preview.error.isEmpty()&&!preview.image.isNull()&&preview.image.size()==QSize(595,842)&&
              fingerprint(source)==beforeBatch&&!QFileInfo::exists(batchOutput),
              "Render real edited page in RAM without generating a PDF file");
        const auto published=pdfedit::replaceObjects(source,batch,batchOutput,beforeBatch);
        CHECK(published.ok&&info(batchOutput).pages==2&&fingerprint(source)==beforeBatch,
              "Apply multiple pages of text changes in one verified export");
        if(published.ok){
            const auto first=pdfedit::inspectTextObjects(batchOutput,1,fingerprint(batchOutput));
            const auto second=pdfedit::inspectTextObjects(batchOutput,2,fingerprint(batchOutput));
            CHECK(first.error.isEmpty()&&second.error.isEmpty()&&first.objects.size()==1&&second.objects.size()==1&&
                  first.objects[0].text=="REPLACED 1"&&second.objects[0].text=="REPLACED 2",
                  "All text changes persisted across pages");
        }
        auto invalidBatch=batch;invalidBatch.append(batch.first());
        CHECK(!pdfedit::replaceObjects(source,invalidBatch,P("native-batch-duplicate.pdf"),beforeBatch).ok&&
              !QFileInfo::exists(P("native-batch-duplicate.pdf"))&&fingerprint(source)==beforeBatch,
              "Duplicate object changes reject the entire batch");
        invalidBatch=batch;invalidBatch[1].oldText="MISSING";
        CHECK(!pdfedit::replaceObjects(source,invalidBatch,P("native-batch-missing.pdf"),beforeBatch).ok&&
              !QFileInfo::exists(P("native-batch-missing.pdf"))&&fingerprint(source)==beforeBatch,
              "Failure on later page never publishes a partially edited PDF");
        const auto edited=pdfedit::replaceObject(source,1,"ORIGINAL 1","REPLACED 1",dest,fingerprint(source));
        CHECK(edited.ok&&readFile(source)==original&&info(dest).pages==2,"PDFium edits original text object");
        if(edited.ok){
            const auto chained=P("native-edited-note.pdf");
            const auto editedBytes=readFile(dest);
            CHECK(addTextNote({dest,{}},1,50,50,QStringLiteral("Ghi chú tiếp"),chained,fingerprint(dest),true).ok&&
                  qdfOf(chained).contains("/Text")&&info(chained).pages==2&&
                  readFile(dest)==editedBytes&&readFile(source)==original,
                  "continue editing the latest PDF copy without altering either earlier version");
        }
        CHECK(!pdfedit::replaceObject(source,1,"ORIGINAL","REPLACED",P("native-partial.pdf")).ok,"reject partial object");
        const auto blockSource=P("native-block.pdf"),blockDest=P("native-block-edited.pdf");
        const auto blockBytes=makeCustomPdf({{"BT /F1 24 Tf 72 720 Td (LINE ONE) Tj ET BT /F1 24 Tf 72 692 Td (LINE TWO) Tj ET BT /F1 24 Tf 72 664 Td (LINE THREE) Tj ET BT /F1 24 Tf 350 720 Td (OTHER COLUMN) Tj ET",nullptr}});
        writeFile(blockSource,blockBytes);
        const auto blockIdentity=fingerprint(blockSource);
        const auto blockInventory=pdfedit::inspectTextObjects(blockSource,1,blockIdentity);
        CHECK(blockInventory.error.isEmpty()&&blockInventory.objects.size()==4,"Load real three-line PDF block and neighbouring column");
        if(blockInventory.objects.size()==4){
            const auto lines=pdfedit::textBlockAt(blockInventory.objects,1);
            QVector<pdfedit::TextChange> blockPlan;QString blockError;
            CHECK(lines==QVector<int>({0,1,2}),"PDF block contains ordered lines, not adjacent column");
            CHECK(!pdfedit::planTextBlock(1,blockInventory.objects,lines,"ONE\nTWO",&blockPlan,&blockError),
                  "Block rejects changed line count without mutating source");
            if(pdfedit::planTextBlock(1,blockInventory.objects,lines,"NEW ONE\nNEW TWO\nNEW THREE",&blockPlan,&blockError)){
                auto staged=pdfedit::previewTextChanges(blockSource,blockPlan,1,QSize(595,842),blockIdentity);
                CHECK(staged.error.isEmpty()&&!staged.image.isNull()&&fingerprint(blockSource)==blockIdentity&&!QFileInfo::exists(blockDest),
                      "Block updates native PDF raster without disk publication");
                const auto saved=pdfedit::replaceObjects(blockSource,blockPlan,blockDest,blockIdentity);
                CHECK(saved.ok&&readFile(blockSource)==blockBytes,"Publish verified multiline PDF edit atomically");
                if(saved.ok){
                    const auto result=pdfedit::inspectTextObjects(blockDest,1,fingerprint(blockDest));
                    CHECK(result.objects.size()==4&&result.objects[0].text=="NEW ONE"&&result.objects[1].text=="NEW TWO"&&
                          result.objects[2].text=="NEW THREE"&&result.objects[3].text=="OTHER COLUMN",
                          "All new block lines are real extractable text; other column unchanged");
                }
            }else CHECK(false,"Plan multiline native block");
        }
        const auto duplicate=P("native-duplicate.pdf"),duplicateOut=P("native-duplicate-edited.pdf");
        const auto duplicateBytes=makeCustomPdf({{"BT /F1 24 Tf 72 720 Td (SAME) Tj ET BT /F1 24 Tf 72 400 Td (SAME) Tj ET",nullptr}});
        writeFile(duplicate,duplicateBytes);
        const auto inventory=pdfedit::inspectTextObjects(duplicate,1,fingerprint(duplicate));
        CHECK(inventory.error.isEmpty()&&inventory.objects.size()==2,
              "Native PDF inventory locates both repeated text objects");
        if(inventory.objects.size()==2){
            const auto& first=inventory.objects[0];const auto& second=inventory.objects[1];
            CHECK(first.text=="SAME"&&second.text=="SAME"&&
                  pdfedit::hitTextObject(inventory.objects,first.bounds.center())==0&&
                  pdfedit::hitTextObject(inventory.objects,second.bounds.center())==1,
                  "Exact PDF object geometry distinguishes identical text");
            pdfedit::PreviewSource cached;
            const auto identity=fingerprint(duplicate);
            pdfedit::ObjectChanges journal;
            // Reverse journal order relative to native object order.
            journal.text.append({1,"SAME","SECOND",second.bounds.center()});
            journal.text.append({1,"SAME","FIRST",first.bounds.center()});
            const bool loaded=cached.load(duplicate,identity);
            const auto preview=cached.render(journal,1,QSize(595,842));
            const auto bounds=cached.textBoundsForPage(journal,1);
            CHECK(loaded&&preview.error.isEmpty()&&bounds.size()==2&&!bounds[0].isEmpty()&&!bounds[1].isEmpty()&&
                  bounds[0].center().y()>bounds[1].center().y()&&
                  bounds[0]==cached.textBounds(journal,1,journal.text[0])&&
                  bounds[1]==cached.textBounds(journal,1,journal.text[1]),
                  "Batch glyph bounds retain journal order for two independent same-page targets");
            auto stale=journal;stale.text[0].newText="STALE";
            const auto staleBounds=cached.textBoundsForPage(stale,1);
            const auto otherPage=cached.textBoundsForPage(journal,2);
            CHECK(staleBounds.size()==2&&staleBounds[0].isEmpty()&&staleBounds[1].isEmpty()&&
                  otherPage.size()==2&&otherPage[0].isEmpty()&&otherPage[1].isEmpty()&&
                  fingerprint(duplicate)==identity,
                  "Batch bounds reject stale journals and wrong pages without writing PDF");
            auto overlapping=inventory.objects;overlapping[1].bounds=overlapping[0].bounds;
            CHECK(pdfedit::hitTextObject(overlapping,first.bounds.center())==-1,
                  "Overlapping text objects are never guessed");
        }
        CHECK(pdfedit::hitTextObject(inventory.objects,QPointF(.99,.99))==-1&&
              !pdfedit::inspectTextObjects(duplicate,1,QByteArray(32,'x')).error.isEmpty()&&
              readFile(duplicate)==duplicateBytes,"Inventory rejects stale source and empty-space hits without writes");
        CHECK(!pdfedit::replaceObject(duplicate,1,"SAME","NEW",duplicateOut,fingerprint(duplicate)).ok,
              "duplicate text without location is ambiguous");
        CHECK(!pdfedit::replaceObject(duplicate,1,"SAME","NEW",duplicateOut,fingerprint(duplicate),QPointF(.99,.99)).ok,
              "duplicate text outside selection is rejected");
        CHECK(pdfedit::replaceObject(duplicate,1,"SAME","NEW",duplicateOut,fingerprint(duplicate),QPointF(90.0/595,1-730.0/842)).ok&&
              info(duplicateOut).pages==1&&readFile(duplicate)==duplicateBytes,
              "edit one repeated text object by page location");
#ifdef DUNG_HAVE_PDFIUM_EDIT
        const auto fallbackSource=P("native-fallback.pdf"),fallbackDest=P("native-fallback-edited.pdf");
        const auto fallbackBytes=makeCustomPdf({{"BT /F1 24 Tf 72 720 Td (ORIGINAL) Tj ET BT /F1 24 Tf 72 600 Td (KEEP ME) Tj ET",nullptr}});
        writeFile(fallbackSource,fallbackBytes);
        const auto fallbackIdentity=fingerprint(fallbackSource);
        const auto vietnamese=QStringLiteral("Tiếng Việt");
        const auto beforeFallback=pdfedit::inspectTextObjects(fallbackSource,1,fallbackIdentity);
        if(beforeFallback.objects.size()==2){
            const QVector<pdfedit::TextChange> fallbackPlan{{1,"ORIGINAL",vietnamese,beforeFallback.objects[0].bounds.center()}};
            const auto staged=pdfedit::previewTextChanges(fallbackSource,fallbackPlan,1,QSize(595,842),fallbackIdentity);
            CHECK(staged.error.isEmpty()&&!staged.image.isNull()&&readFile(fallbackSource)==fallbackBytes,
                  QStringLiteral("Preview Vietnamese replacement when original font lacks glyphs: ")+staged.error);
            const auto saved=pdfedit::replaceObjects(fallbackSource,fallbackPlan,fallbackDest,fallbackIdentity);
            CHECK(saved.ok&&readFile(fallbackSource)==fallbackBytes,QStringLiteral("Save Vietnamese font fallback: ")+saved.error);
            if(saved.ok){
                const auto after=pdfedit::inspectTextObjects(fallbackDest,1,fingerprint(fallbackDest));
                CHECK(after.error.isEmpty()&&after.objects.size()==2&&after.objects[0].text==vietnamese&&after.objects[1].text=="KEEP ME",
                      "Fallback text extracts exact Vietnamese and preserves native object order");
                const auto qdf=qdfOf(fallbackDest);
                CHECK(qdf.contains("/ToUnicode")&&qdf.contains("/FontFile2"),"Fallback embeds a real Unicode TrueType font");
            }
        }else CHECK(false,"Read original font fallback fixture");
        const auto vnSource=P("native-vietnamese.pdf"),vnDest=P("native-vietnamese-edited.pdf");
        const auto vn=unicodePdfFixture();
        CHECK(!vn.isEmpty(),"build Vietnamese CID font fixture");
        if(!vn.isEmpty()){
            writeFile(vnSource,vn);
            const auto changed=pdfedit::replaceObject(vnSource,1,QStringLiteral("Tiếng Việt"),QStringLiteral("Việt Nam").normalized(QString::NormalizationForm_D),vnDest);
            if(!changed.ok)std::cerr<<changed.error.toStdString()<<'\n';
            CHECK(changed.ok&&readFile(vnSource)==vn&&info(vnDest).pages==1,"PDFium replaces real Vietnamese text with matching embedded font");
            const auto bad=pdfedit::replaceObject(vnSource,1,QStringLiteral("Tiếng Việt"),QStringLiteral("Việt\nNam"),P("native-vn-linebreak.pdf"));
            CHECK(!bad.ok&&!QFileInfo::exists(P("native-vn-linebreak.pdf")),"reject multiline PDF edit");
        }
#endif
    }else{
        CHECK(!pdfedit::replaceObject(a,1,"A","B",P("no-sdk.pdf")).ok&&!QFileInfo::exists(P("no-sdk.pdf")),"missing optional SDK fails visibly");
    }
    // Real PDF editing session: two revisions, Undo/Redo, branching,
    // refusing overwrite and tampered revisions, then publishing final copy.
    {
        const auto source=P("session-source.pdf");
        const auto original=makePdf(2,QStringLiteral("SESSION"));
        writeFile(source,original);
        PdfEditSession session;
        session.directory=std::make_unique<QTemporaryDir>();
        CHECK(session.directory->isValid(),"create private PDF edit session");
        if(session.directory->isValid()){
            session.original=source;
            const auto initial=session.directory->filePath("initial.pdf");
            CHECK(QFile::copy(source,initial),"snapshot original PDF");
            session.current=initial;session.identity=fingerprint(initial);
            session.history.append({initial,session.identity,0,1});session.cursor=0;
            const auto first=session.directory->filePath("first.pdf");
            const auto second=session.directory->filePath("second.pdf");
            const bool firstOk=addTextNote({initial,{}},1,20,30,QStringLiteral("Ghi chú một"),first,session.identity,true).ok;
            CHECK(firstOk,"edit first session PDF");
            if(firstOk){
                session.appendRevision(first,fingerprint(first),1);
                const bool secondOk=addTextNote({first,{}},2,40,50,QStringLiteral("Ghi chú hai"),second,session.identity,true).ok;
                CHECK(secondOk,"edit second session PDF");
                if(secondOk){
                    session.appendRevision(second,fingerprint(second),2);
                    CHECK(session.canUndo()&&!session.canRedo()&&session.changes==2,"session history tracks edits");
                    CHECK(session.selectRevision(1)&&session.current==first&&session.changes==1&&session.canRedo(),"undo selects actual previous PDF");
                    CHECK(session.selectRevision(2)&&session.current==second&&session.changes==2,"redo selects actual next PDF");
                    CHECK(!session.selectRevision(-1)&&!session.selectRevision(99),"reject invalid history index");
                    CHECK(session.selectRevision(1),"undo before divergent edit");
                    const auto alternate=session.directory->filePath("alternate.pdf");
                    if(addTextNote({first,{}},1,60,60,QStringLiteral("Ghi chú thay thế"),alternate,session.identity,true).ok){
                        session.appendRevision(alternate,fingerprint(alternate),1);
                        CHECK(!session.canRedo()&&!QFileInfo::exists(second),"new edit discards obsolete redo branch");
                        const auto final=P("session-final.pdf");
                        CHECK(!publishSession(session,source)&&readFile(source)==original,"never overwrite original PDF");
                        CHECK(publishSession(session,final)&&fingerprint(final)==session.identity&&info(final).pages==2,
                              "publish a verified final PDF");
                        CHECK(!publishSession(session,final),"never overwrite exported final PDF");
                        const auto before=readFile(final);
                        writeFile(alternate,QByteArray("tampered"));
                        CHECK(!session.selectRevision(session.cursor)&&!publishSession(session,P("session-tampered.pdf"))&&
                              !QFileInfo::exists(P("session-tampered.pdf"))&&readFile(final)==before&&readFile(source)==original,
                              "reject tampered working PDF and preserve published files");
                    }else CHECK(false,"create divergent revision");
                }
            }
        }
    }
    // --- helper kiểm tra chữ ASCII (dùng trong giao diện để báo trước)
    CHECK(isAsciiText(QStringLiteral("Trang {n}/{total} - CONFIDENTIAL")), "isAsciiText: chữ không dấu hợp lệ");
    CHECK(!isAsciiText(QStringLiteral("Trang {n} - Bảo mật")), "isAsciiText: chữ có dấu bị nhận ra");
    CHECK(!isAsciiText(QStringLiteral("a\tb")), "isAsciiText: ký tự điều khiển bị nhận ra");

    // --- dọn dẹp
    CHECK(tempLeftovers(d) == 0, "không còn tệp tạm ~dung-* trong thư mục làm việc");
    CHECK(suggestOutputPath(a).endsWith(QStringLiteral("a - Dũng Office.pdf")), "đề xuất tên tệp kết quả");

    std::cout << "\nĐạt " << g_pass << ", lỗi " << g_fail << "\n";
    std::cout << (g_fail ? "KẾT QUẢ: CÓ LỖI\n" : "KẾT QUẢ: TẤT CẢ ĐẠT\n");
    return g_fail ? 1 : 0;
}
