// SPDX-License-Identifier: MPL-2.0
#include "PdfTextEdit.h"
#include <QFile>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QDir>
#include <QTemporaryDir>
#include <QMutex>
#include <QMutexLocker>
#include <QVector>
#include <QMap>
#include <QSet>
#include <QImageReader>
#include <QImage>
#include <QRawFont>
#include <QCoreApplication>
#include <cmath>
#include <algorithm>
#include <utility>
#include <cstring>
#include <optional>
#ifdef DUNG_HAVE_PDFIUM_EDIT
#include <fpdfview.h>
#include <fpdf_edit.h>
#include <fpdf_text.h>
#include <fpdf_save.h>
#include <fpdf_signature.h>
#include <fpdf_formfill.h>
#endif
namespace pdfedit {
QVector<int> textBlockAt(const QVector<TextObject>& objects,int anchor){
    if(anchor<0||anchor>=objects.size()||objects.size()>10000)return {};
    const auto first=objects[anchor].bounds;
    if(first.isEmpty()||!QRectF(0,0,1,1).contains(first))return {};
    // Keep same-column, similar-height lines. Never infer reading order across columns.
    QVector<int> candidates;
    for(int i=0;i<objects.size();++i){
        const auto r=objects[i].bounds;
        if(r.isEmpty()||!QRectF(0,0,1,1).contains(r))continue;
        if(r.height()<first.height()*.65||r.height()>first.height()*1.5)continue;
        if(std::abs(r.left()-first.left())>first.height()*.65)continue;
        if(!editableText(objects[i].text))continue;
        candidates.append(i);
    }
    std::sort(candidates.begin(),candidates.end(),[&](int a,int b){return objects[a].bounds.top()<objects[b].bounds.top();});
    const int start=candidates.indexOf(anchor);
    if(start<0)return {};
    auto adjacent=[&](int a,int b){
        const auto x=objects[a].bounds,y=objects[b].bounds;
        const qreal h=qMax(x.height(),y.height());
        const qreal gap=y.top()-x.bottom();
        return gap>=0&&gap<=h*1.2&&std::abs(y.left()-x.left())<=h*.65;
    };
    int lo=start,hi=start;
    while(lo>0&&adjacent(candidates[lo-1],candidates[lo]))--lo;
    while(hi+1<candidates.size()&&adjacent(candidates[hi],candidates[hi+1]))++hi;
    if(hi-lo+1<2||hi-lo+1>20)return {};
    QVector<int> lines;
    for(int k=lo;k<=hi;++k)lines.append(candidates[k]);
    // Reject ambiguous overlapping objects or fragmented lines in the selected column.
    for(int i:lines){
        const auto r=objects[i].bounds;
        for(int j=0;j<objects.size();++j){
            if(i==j)continue;
            const auto other=objects[j].bounds;
            if(r.intersects(other))return {};
            if(other.top()<r.bottom()&&other.bottom()>r.top()&&
               other.left()>=r.right()&&other.left()-r.right()<r.height()*.75)return {};
        }
    }
    return lines;
}
bool planTextBlock(int page,const QVector<TextObject>& objects,const QVector<int>& lines,
                   const QString& replacement,QVector<TextChange>* changes,QString* error){
    auto reject=[&](const QString& why){if(error)*error=why;return false;};
    if(!changes||page<1||lines.size()<2||lines.size()>20||
       replacement.size()>10020||textBlockAt(objects,lines.first())!=lines)
        return reject(QStringLiteral("Khối chữ không hợp lệ hoặc không xác định được từng dòng."));
    const auto values=replacement.split(QLatin1Char('\n'));
    if(values.size()!=lines.size())return reject(QStringLiteral("Giữ nguyên số dòng trong khối này."));
    QVector<TextChange> planned;
    for(int i=0;i<lines.size();++i){
        const auto& original=objects[lines[i]];
        const auto value=values[i].normalized(QString::NormalizationForm_C);
        if(!editableText(value))return reject(QStringLiteral("Mỗi dòng cần 1–500 ký tự in được."));
        planned.append({page,original.text,value,original.bounds.center()});
    }
    *changes=std::move(planned);if(error)error->clear();return true;
}
bool available(){
#ifdef DUNG_HAVE_PDFIUM_EDIT
    return true;
#else
    return false;
#endif
}
static dungpdf::Result fail(const QString& error){dungpdf::Result r;r.error=error;return r;}
#ifdef DUNG_HAVE_PDFIUM_EDIT
namespace {
QMutex mutex;
// All calls, including retained read-only documents, are serialized by mutex.
int libraryUsers=0;
struct Session{
    Session(){if(libraryUsers++==0)FPDF_InitLibrary();}
    ~Session(){if(--libraryUsers==0)FPDF_DestroyLibrary();}
    Session(const Session&)=delete;
    Session& operator=(const Session&)=delete;
};
struct Doc{FPDF_DOCUMENT p;~Doc(){if(p)FPDF_CloseDocument(p);}};
struct DraftDocument {
    FPDF_DOCUMENT document=nullptr;
    ObjectChanges changes;
    quint64 hits=0,builds=0,updates=0;
    QMap<int,QMap<int,QRectF>> imageTargets;
    QMap<int,QVector<int>> textTargets;
    QMap<int,QStringList> expectedText;
    void clear(){if(document)FPDF_CloseDocument(document);document=nullptr;changes={};imageTargets.clear();textTargets.clear();expectedText.clear();}
};
bool sameJournal(const ObjectChanges& a,const ObjectChanges& b){
    if(a.text.size()!=b.text.size()||a.images.size()!=b.images.size()||a.deletedImages.size()!=b.deletedImages.size()||a.assets.size()!=b.assets.size())return false;
    for(qsizetype i=0;i<a.assets.size();++i){const auto& x=a.assets[i];const auto& y=b.assets[i];if(x.page!=y.page||x.selected!=y.selected||x.center!=y.center||x.widthPercent!=y.widthPercent||x.overrideBounds!=y.overrideBounds||x.pixels.cacheKey()!=y.pixels.cacheKey())return false;}
    for(qsizetype i=0;i<a.deletedImages.size();++i)if(a.deletedImages[i].page!=b.deletedImages[i].page||a.deletedImages[i].selected!=b.deletedImages[i].selected)return false;
    for(qsizetype i=0;i<a.text.size();++i){
        const auto& x=a.text[i];const auto& y=b.text[i];
        if(x.page!=y.page||x.oldText!=y.oldText||x.newText!=y.newText||x.selected!=y.selected||x.fillColor!=y.fillColor||x.scale!=y.scale)return false;
    }
    for(qsizetype i=0;i<a.images.size();++i){
        const auto& x=a.images[i];const auto& y=b.images[i];
        if(x.page!=y.page||x.selected!=y.selected||x.bounds!=y.bounds)return false;
    }
    return true;
}
struct Page{FPDF_PAGE p;~Page(){if(p)FPDF_ClosePage(p);}};
struct Text{FPDF_TEXTPAGE p;~Text(){if(p)FPDFText_ClosePage(p);}};
QString readText(FPDF_PAGEOBJECT o,FPDF_TEXTPAGE t){
    auto n=FPDFTextObj_GetText(o,t,nullptr,0);
    if(n<2||n>65536||n%2)return {};
    QVector<FPDF_WCHAR> b; b.resize(int(n/2));
    if(FPDFTextObj_GetText(o,t,b.data(),n)!=n||b.last()!=0)return {};
    return QString::fromUtf16(reinterpret_cast<const char16_t*>(b.constData()),b.size()-1);
}
// Only use known local TrueType candidates with editable embedding rights.
// Explicit CID mappings preserve Vietnamese text extraction across PDFium builds.
FPDF_PAGEOBJECT fallbackLatinText(FPDF_DOCUMENT doc,FPDF_PAGEOBJECT original,const QString& value){
    bool nonAscii=false;
    for(const QChar ch:value){
        const auto u=ch.unicode();
        if(u>127)nonAscii=true;
        if(!(u>=32&&u<=126)&&!(u>=0x00a0&&u<=0x024f)&&!(u>=0x1e00&&u<=0x1eff))return nullptr;
    }
    if(!nonAscii||FPDFPageObj_CountMarks(original)!=0)return nullptr;
    FS_MATRIX matrix{};float size=0;
    unsigned int r=0,g=0,b=0,alpha=0;
    if(!FPDFPageObj_GetMatrix(original,&matrix)||matrix.a<=0||matrix.d<=0||
       std::abs(matrix.b)>.0001||std::abs(matrix.c)>.0001||
       !FPDFTextObj_GetFontSize(original,&size)||!std::isfinite(size)||size<=0||size>400||
       !FPDFPageObj_GetFillColor(original,&r,&g,&b,&alpha))return nullptr;
    QStringList candidates{
        QDir(QCoreApplication::applicationDirPath()).filePath("fonts/DejaVuSans.ttf"),
        QDir(QCoreApplication::applicationDirPath()).filePath("engine/share/fonts/truetype/DejaVuSans.ttf"),
        QStringLiteral("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"),
        QStringLiteral("/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf")
    };
#ifdef Q_OS_WIN
    candidates.append(QDir(qEnvironmentVariable("WINDIR","C:/Windows")).filePath("Fonts/arial.ttf"));
#endif
    for(const auto& path:candidates){
        QFile file(path);
        if(!file.open(QIODevice::ReadOnly)||file.size()<=0||file.size()>16*1024*1024)continue;
        const auto bytes=file.readAll();
        const QRawFont font(bytes,size,QFont::PreferNoHinting);
        if(!font.isValid())continue;
        // OS/2 fsType: reject restricted, bitmap-only, and preview/print-only
        // embedding; the complete font is embedded (no subsetting).
        const auto os2=font.fontTable("OS/2");
        if(os2.size()<10)continue;
        const unsigned fsType=(unsigned(uchar(os2[8]))<<8)|unsigned(uchar(os2[9]));
        if((fsType&0x0002)||(fsType&0x0200)||((fsType&0x0004)&&!(fsType&0x0008)))continue;
        QMap<ushort,uint32_t> cids;
        QByteArray cidMap(2,'\0');
        QVector<QByteArray> pairs;
        QVector<uint32_t> codes;
        bool supported=true;
        for(const QChar ch:value){
            const auto u=ch.unicode();
            if(!cids.contains(u)){
                const auto glyphs=font.glyphIndexesForString(QString(ch));
                if(glyphs.size()!=1||glyphs[0]==0||glyphs[0]>65535){supported=false;break;}
                const uint32_t cid=uint32_t(cids.size()+1),glyph=glyphs[0];
                cids.insert(u,cid);
                cidMap.append(char((glyph>>8)&255));cidMap.append(char(glyph&255));
                pairs.append("<"+QByteArray::number(cid,16).rightJustified(4,'0')+"> <"+
                             QByteArray::number(u,16).rightJustified(4,'0')+">\n");
            }
            codes.append(cids.value(u));
        }
        if(!supported)continue;
        QByteArray cmap="/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n"
            "/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n"
            "/CMapName /DungOfficeFallback def\n/CMapType 2 def\n"
            "1 begincodespacerange\n<0000> <FFFF>\nendcodespacerange\n";
        for(int start=0;start<pairs.size();start+=100){
            const int count=qMin(100,int(pairs.size())-start);
            cmap+=QByteArray::number(count)+" beginbfchar\n";
            for(int i=start;i<start+count;++i)cmap+=pairs[i];
            cmap+="endbfchar\n";
        }
        cmap+="endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n";
        auto face=FPDFText_LoadCidType2Font(doc,reinterpret_cast<const uint8_t*>(bytes.constData()),
            uint32_t(bytes.size()),cmap.constData(),reinterpret_cast<const uint8_t*>(cidMap.constData()),uint32_t(cidMap.size()));
        if(!face)continue;
        auto object=FPDFPageObj_CreateTextObj(doc,face,size);
        FPDFFont_Close(face);
        if(!object)continue;
        if(FPDFText_SetCharcodes(object,codes.constData(),size_t(codes.size()))&&
           FPDFPageObj_SetMatrix(object,&matrix)&&FPDFPageObj_SetFillColor(object,r,g,b,alpha))
            return object;
        FPDFPageObj_Destroy(object);
    }
    return nullptr;
}
struct Writer:FPDF_FILEWRITE{
    QFile* f;
    explicit Writer(QFile* file):f(file){
        version=1;
        WriteBlock=[](FPDF_FILEWRITE* self,const void* data,unsigned long size)->int{
            return static_cast<Writer*>(self)->f->write(static_cast<const char*>(data),qint64(size))==qint64(size);
        };
    }
};
QStringList texts(FPDF_PAGE p,FPDF_TEXTPAGE t){
    QStringList result;
    for(int i=0;i<FPDFPage_CountObjects(p);++i){
        auto o=FPDFPage_GetObject(p,i);
        if(o&&FPDFPageObj_GetType(o)==FPDF_PAGEOBJ_TEXT)result<<readText(o,t);
    }
    return result;
}
}
#endif
#ifdef DUNG_HAVE_PDFIUM_EDIT
namespace {
TextInventory inspectTextDocument(FPDF_DOCUMENT document,int page){
    TextInventory result;
    auto reject=[&](const QString& message){result.objects.clear();result.error=message;return result;};
    if(!document||FPDF_GetSecurityHandlerRevision(document)!=-1||FPDF_GetSignatureCount(document)!=0||
       FPDF_GetFormType(document)!=FORMTYPE_NONE)
        return reject(QStringLiteral("Chưa hỗ trợ chỉnh PDF mã hóa, có chữ ký hoặc form."));
    if(page<1||page>FPDF_GetPageCount(document))return reject(QStringLiteral("Trang không hợp lệ."));
    Page pg{FPDF_LoadPage(document,page-1)};
    if(!pg.p)return reject(QStringLiteral("Không mở được trang."));
    const double pw=FPDF_GetPageWidthF(pg.p),ph=FPDF_GetPageHeightF(pg.p);
    FS_RECTF box{};
    if(FPDFPage_GetRotation(pg.p)!=0||!FPDF_GetPageBoundingBox(pg.p,&box)||
       !std::isfinite(pw)||!std::isfinite(ph)||pw<=0||ph<=0||
       std::abs(box.left)>.01||std::abs(box.bottom)>.01||
       std::abs(box.right-pw)>.01||std::abs(box.top-ph)>.01)
        return reject(QStringLiteral("Chưa hỗ trợ chọn đối tượng trên trang xoay hoặc có gốc tọa độ khác 0."));
    const int count=FPDFPage_CountObjects(pg.p);
    if(count<0||count>50000)return reject(QStringLiteral("Trang quá phức tạp."));
    Text tp{FPDFText_LoadPage(pg.p)};
    if(!tp.p)return reject(QStringLiteral("Không đọc được lớp chữ."));
    for(int i=0;i<count;++i){
        auto object=FPDFPage_GetObject(pg.p,i);
        if(!object||FPDFPageObj_GetType(object)!=FPDF_PAGEOBJ_TEXT||
           FPDFTextObj_GetTextRenderMode(object)!=FPDF_TEXTRENDERMODE_FILL)continue;
        FS_MATRIX matrix{};
        if(!FPDFPageObj_GetMatrix(object,&matrix)||matrix.a<=0||matrix.d<=0||
           std::abs(matrix.b)>.0001||std::abs(matrix.c)>.0001)continue;
        const auto text=readText(object,tp.p);
        if(!editableText(text))continue;
        float l=0,b=0,r=0,t=0;
        if(!FPDFPageObj_GetBounds(object,&l,&b,&r,&t)||
           !std::isfinite(l)||!std::isfinite(b)||!std::isfinite(r)||!std::isfinite(t)||
           l<0||b<0||r>pw||t>ph||r<=l||t<=b)continue;
        if(result.objects.size()>=10000)return reject(QStringLiteral("Quá nhiều đối tượng chữ."));
        result.objects.append({text,QRectF(l/pw,1-t/ph,(r-l)/pw,(t-b)/ph)});
    }
    return result;
}
ImageSelection inspectImageDocument(FPDF_DOCUMENT document,int page,QPointF point){
    auto reject=[](const QString& message){return ImageSelection{{},message};};
    if(!std::isfinite(point.x())||!std::isfinite(point.y())||!QRectF(0,0,1,1).contains(point))
        return reject(QStringLiteral("Vị trí chọn ảnh không hợp lệ."));
    if(!document||FPDF_GetSecurityHandlerRevision(document)!=-1||FPDF_GetSignatureCount(document)!=0||
       FPDF_GetFormType(document)!=FORMTYPE_NONE||page<1||page>FPDF_GetPageCount(document))
        return reject(QStringLiteral("Chưa hỗ trợ chỉnh ảnh trên PDF này."));
    Page pg{FPDF_LoadPage(document,page-1)};
    if(!pg.p)return reject(QStringLiteral("Không mở được trang."));
    const double pw=FPDF_GetPageWidthF(pg.p),ph=FPDF_GetPageHeightF(pg.p);
    FS_RECTF box{};
    if(FPDFPage_GetRotation(pg.p)!=0||!FPDF_GetPageBoundingBox(pg.p,&box)||
       !std::isfinite(pw)||!std::isfinite(ph)||pw<=0||ph<=0||
       std::abs(box.left)>.01||std::abs(box.bottom)>.01||
       std::abs(box.right-pw)>.01||std::abs(box.top-ph)>.01)
        return reject(QStringLiteral("Chưa hỗ trợ trang xoay hoặc gốc tọa độ khác 0."));
    const int count=FPDFPage_CountObjects(pg.p);
    if(count<0||count>50000)return reject(QStringLiteral("Trang quá phức tạp."));
    FPDF_PAGEOBJECT found=nullptr;
    for(int i=0;i<count;++i){
        auto o=FPDFPage_GetObject(pg.p,i);
        if(!o||FPDFPageObj_GetType(o)!=FPDF_PAGEOBJ_IMAGE)continue;
        float l=0,b=0,r=0,t=0;
        if(!FPDFPageObj_GetBounds(o,&l,&b,&r,&t))continue;
        const QRectF rect(l/pw,1-t/ph,(r-l)/pw,(t-b)/ph);
        if(!rect.contains(point))continue;
        if(found)return reject(QStringLiteral("Có nhiều ảnh chồng nhau tại vị trí chọn."));
        found=o;
    }
    if(!found)return reject(QStringLiteral("Không tìm thấy ảnh độc lập tại vị trí chọn."));
    FS_MATRIX m{};
    if(!FPDFPageObj_GetMatrix(found,&m)||!std::isfinite(m.a)||!std::isfinite(m.d)||
       !std::isfinite(m.e)||!std::isfinite(m.f)||m.a<=0||m.d<=0||
       std::abs(m.b)>.0001||std::abs(m.c)>.0001)
        return reject(QStringLiteral("Chưa hỗ trợ ảnh xoay, nghiêng hoặc lật."));
    const QRectF bounds(m.e/pw,1-(m.f+m.d)/ph,m.a/pw,m.d/ph);
    if(bounds.isEmpty()||!QRectF(0,0,1,1).contains(bounds))
        return reject(QStringLiteral("Ảnh vượt ngoài trang."));
    return {bounds,{}};
}
}
#endif
struct PreviewSource::NativeReadState {
#ifdef DUNG_HAVE_PDFIUM_EDIT
    // Own the bytes independently so PDFium never references a freed buffer.
    QByteArray bytes;
    FPDF_DOCUMENT document=nullptr;
    DraftDocument draft;
    std::unique_ptr<Session> session;
    explicit NativeReadState(const QByteArray& data):bytes(data){
        QMutexLocker lock(&mutex);
        session=std::make_unique<Session>();
        document=FPDF_LoadMemDocument64(bytes.constData(),size_t(bytes.size()),nullptr);
    }
    ~NativeReadState(){
        QMutexLocker lock(&mutex);
        draft.clear();
        if(document)FPDF_CloseDocument(document);
        session.reset();
    }
#else
    explicit NativeReadState(const QByteArray&){}
#endif
};
PreviewSource::DraftStats PreviewSource::draftStats()const{
#ifdef DUNG_HAVE_PDFIUM_EDIT
    QMutexLocker lock(&mutex);
    if(m_native)return {m_native->draft.builds,m_native->draft.hits,m_native->draft.updates};
#endif
    return {};
}
QRectF PreviewSource::textBounds(const ObjectChanges& journal,int page,const TextChange& target)const{
    int selected=-1;
    for(int i=0;i<journal.text.size();++i){
        const auto& change=journal.text[i];
        if(change.page==page&&change.oldText==target.oldText&&change.selected==target.selected){
            if(selected>=0)return {};
            selected=i;
        }
    }
    if(selected<0)return {};
    return collectTextBounds(journal,page,selected).value(selected);
}
QVector<QRectF> PreviewSource::textBoundsForPage(const ObjectChanges& journal,int page)const{
    return collectTextBounds(journal,page,-1);
}
QVector<QRectF> PreviewSource::collectTextBounds(const ObjectChanges& journal,int page,int onlyIndex)const{
    QVector<QRectF> result(journal.text.size());
#ifdef DUNG_HAVE_PDFIUM_EDIT
    QMutexLocker lock(&mutex);
    if(!m_native||!m_native->draft.document||!sameJournal(m_native->draft.changes,journal))return result;
    const auto& draft=m_native->draft;
    if(page<1||page>FPDF_GetPageCount(draft.document))return result;
    const auto targets=draft.textTargets.value(page);
    const auto expected=draft.expectedText.value(page);
    QMap<int,int> requested;
    int ordinal=0;
    for(int i=0;i<journal.text.size();++i){
        if(journal.text[i].page!=page)continue;
        if(ordinal>=targets.size())return result;
        const int index=targets[ordinal++];
        if(index<0||index>=expected.size()||requested.contains(index))return result;
        if(onlyIndex<0||i==onlyIndex)requested.insert(index,i);
    }
    if(ordinal!=targets.size()||requested.isEmpty())return result;
    Page pg{FPDF_LoadPage(draft.document,page-1)};
    if(!pg.p)return result;
    const double w=FPDF_GetPageWidthF(pg.p),h=FPDF_GetPageHeightF(pg.p);
    if(!std::isfinite(w)||!std::isfinite(h)||w<=0||h<=0||FPDFPage_GetRotation(pg.p)!=0)return result;
    FS_RECTF pageBox{};
    if(!FPDF_GetPageBoundingBox(pg.p,&pageBox)||std::abs(pageBox.left)>.01||
       std::abs(pageBox.bottom)>.01||std::abs(pageBox.right-w)>.01||std::abs(pageBox.top-h)>.01)return result;
    Text tp{FPDFText_LoadPage(pg.p)};
    if(!tp.p)return result;
    int n=0;
    const int count=FPDFPage_CountObjects(pg.p);
    for(int i=0;i<count&&!requested.isEmpty();++i){
        auto object=FPDFPage_GetObject(pg.p,i);
        if(!object||FPDFPageObj_GetType(object)!=FPDF_PAGEOBJ_TEXT)continue;
        const int index=n++;
        const auto slot=requested.find(index);
        if(slot==requested.end())continue;
        const int destination=slot.value();
        requested.erase(slot);
        if(FPDFTextObj_GetTextRenderMode(object)!=FPDF_TEXTRENDERMODE_FILL)continue;
        FS_MATRIX matrix{};
        if(!FPDFPageObj_GetMatrix(object,&matrix)||matrix.a<=0||matrix.d<=0||
           std::abs(matrix.b)>.0001||std::abs(matrix.c)>.0001)continue;
        if(readText(object,tp.p)!=expected[index])continue;
        float l=0,b=0,r=0,t=0;
        if(!FPDFPageObj_GetBounds(object,&l,&b,&r,&t)||
           !std::isfinite(l)||!std::isfinite(b)||!std::isfinite(r)||!std::isfinite(t)||
           r<=l||t<=b||l<0||b<0||r>w||t>h)continue;
        result[destination]=QRectF(l/w,1-t/h,(r-l)/w,(t-b)/h);
    }
#endif
    return result;
}
QRectF PreviewSource::assetBounds(const ObjectChanges::ImageAsset& asset)const{
#ifdef DUNG_HAVE_PDFIUM_EDIT
    QMutexLocker lock(&mutex);
    if(!m_native||!m_native->document||asset.page<1||asset.page>FPDF_GetPageCount(m_native->document)||asset.pixels.isNull())return {};
    Page page{FPDF_LoadPage(m_native->document,asset.page-1)};
    if(!page.p)return {};
    const double pw=FPDF_GetPageWidthF(page.p),ph=FPDF_GetPageHeightF(page.p);
    if(!std::isfinite(pw)||!std::isfinite(ph)||pw<=0||ph<=0||FPDFPage_GetRotation(page.p)!=0)return {};
    if(!asset.overrideBounds.isEmpty())return asset.overrideBounds;
    double w=pw*asset.widthPercent/100,h=w*asset.pixels.height()/asset.pixels.width();
    QPointF center=asset.center;
    if(asset.selected){
        const auto original=inspectImageDocument(m_native->document,asset.page,*asset.selected);
        if(!original.error.isEmpty()||original.bounds.isEmpty())return {};
        const double fit=qMin(original.bounds.width()*pw/asset.pixels.width(),original.bounds.height()*ph/asset.pixels.height());
        w=asset.pixels.width()*fit;h=asset.pixels.height()*fit;center=original.bounds.center();
    }
    const double scale=qMin(1.,qMin(pw/w,ph/h));w*=scale;h*=scale;
    if(!std::isfinite(w)||!std::isfinite(h)||w<=0||h<=0)return {};
    return QRectF(qBound(0.,center.x()-w/(2*pw),qMax(0.,1-w/pw)),
                  qBound(0.,center.y()-h/(2*ph),qMax(0.,1-h/ph)),w/pw,h/ph);
#else
    return {};
#endif
}
TextInventory PreviewSource::inspectText(int page)const{
#ifdef DUNG_HAVE_PDFIUM_EDIT
    QMutexLocker lock(&mutex);
    if(m_native)return inspectTextDocument(m_native->document,page);
#endif
    return {{},QStringLiteral("Chưa có tài liệu PDF native trong RAM.")};
}
ImageSelection PreviewSource::inspectImage(int page,QPointF point)const{
#ifdef DUNG_HAVE_PDFIUM_EDIT
    QMutexLocker lock(&mutex);
    if(m_native)return inspectImageDocument(m_native->document,page,point);
#endif
    return {{},QStringLiteral("Chưa có tài liệu PDF native trong RAM.")};
}
TextInventory inspectTextObjects(const QString& source,int page,const QByteArray& expectedSource){
    PreviewSource buffer;QString error;
    if(!buffer.load(source,expectedSource,&error))return {{},error};
    return buffer.inspectText(page);
}
ImageSelection inspectImageAt(const QString& source,int page,QPointF point,const QByteArray& expectedSource){
    PreviewSource buffer;QString error;
    if(!buffer.load(source,expectedSource,&error))return {{},error};
    return buffer.inspectImage(page,point);
}
QImage loadImagePixels(const QString& path,QString* error){
    auto reject=[&](const QString& why){if(error)*error=why;return QImage();};
    const QFileInfo info(path);
    if(!info.isFile()||info.size()<=0||info.size()>32LL*1024*1024)return reject(QStringLiteral("Ảnh không hợp lệ hoặc vượt 32 MiB."));
    QImageReader reader(path);reader.setAutoTransform(true);
    const auto size=reader.size();
    if(size.isEmpty()||qint64(size.width())*size.height()>16000000)return reject(QStringLiteral("Ảnh vượt 16 triệu điểm ảnh hoặc không đọc được."));
    auto image=reader.read().convertToFormat(QImage::Format_ARGB32);
    if(image.isNull()||qint64(image.width())*image.height()>16000000)return reject(QStringLiteral("Không đọc được ảnh."));
    if(error)error->clear();
    return image;
}
static dungpdf::Result editImage(const QString& source,int page,const QString& imagePath,
                           std::optional<QPointF> selected,QPointF center,
                           double widthPercent,const QByteArray& expectedSource,const QString& dest,bool deleting=false){
#ifndef DUNG_HAVE_PDFIUM_EDIT
    return fail(QStringLiteral("Bản cài chưa có PDFium Editing SDK."));
#else
    if(expectedSource.size()!=32||!std::isfinite(center.x())||!std::isfinite(center.y())||
       center.x()<0||center.x()>1||center.y()<0||center.y()>1||
       !std::isfinite(widthPercent)||widthPercent>100||(widthPercent<5&&!(selected&&widthPercent==0)))
        return fail(QStringLiteral("Vị trí hoặc kích thước ảnh không hợp lệ."));
    const bool moving=selected.has_value();
    const bool replacing=moving&&!imagePath.isEmpty();
    if(moving&&(!std::isfinite(selected->x())||!std::isfinite(selected->y())||
        selected->x()<0||selected->x()>1||selected->y()<0||selected->y()>1))
        return fail(QStringLiteral("Vùng chọn ảnh không hợp lệ."));
    const QFileInfo target(dest),imgInfo(imagePath);
    if(target.exists()||target.isSymLink()||!QDir(target.absolutePath()).exists())
        return fail(QStringLiteral("Chọn tên tệp mới."));
    QImage image;
    if(!moving||replacing){
        if(!imgInfo.isFile()||imgInfo.size()<=0||imgInfo.size()>32LL*1024*1024)
            return fail(QStringLiteral("Ảnh không hợp lệ hoặc vượt 32 MiB."));
        QImageReader reader(imagePath);reader.setAutoTransform(true);
        const QSize declared=reader.size();
        if(declared.isEmpty()||qint64(declared.width())*declared.height()>16000000)
            return fail(QStringLiteral("Ảnh vượt 16 triệu điểm ảnh hoặc không đọc được."));
        image=reader.read().convertToFormat(QImage::Format_ARGB32);
        if(image.isNull()||qint64(image.width())*image.height()>16000000)
            return fail(QStringLiteral("Không đọc được ảnh."));
    }
    QFile input(source);
    if(!input.open(QIODevice::ReadOnly)||input.size()<=0||input.size()>128LL*1024*1024)
        return fail(QStringLiteral("Nguồn không hợp lệ hoặc vượt 128 MiB."));
    const auto bytes=input.readAll();
    const bool readOk=input.error()==QFileDevice::NoError&&bytes.size()==input.size();
    input.close();
    if(!readOk||QCryptographicHash::hash(bytes,QCryptographicHash::Sha256)!=expectedSource)
        return fail(QStringLiteral("PDF nguồn đã thay đổi."));
    QMutexLocker lock(&mutex);Session session;
    Doc doc{FPDF_LoadMemDocument64(bytes.constData(),size_t(bytes.size()),nullptr)};
    if(!doc.p||FPDF_GetSecurityHandlerRevision(doc.p)!=-1||FPDF_GetSignatureCount(doc.p)!=0||
       FPDF_GetFormType(doc.p)!=FORMTYPE_NONE)
        return fail(QStringLiteral("Chưa hỗ trợ PDF mã hóa, chữ ký số hoặc form khi chèn ảnh."));
    const int pages=FPDF_GetPageCount(doc.p);
    if(page<1||page>pages)return fail(QStringLiteral("Trang không hợp lệ."));
    QStringList originalText;int originalCount=0,originalImages=0,selectedIndex=-1;double x=0,y=0,w=0,h=0;
    {
        Page pg{FPDF_LoadPage(doc.p,page-1)};
        if(!pg.p)return fail(QStringLiteral("Không mở được trang."));
        const double pw=FPDF_GetPageWidthF(pg.p),ph=FPDF_GetPageHeightF(pg.p);
        FS_RECTF box{};
        if(FPDFPage_GetRotation(pg.p)!=0||!FPDF_GetPageBoundingBox(pg.p,&box)||
           !std::isfinite(pw)||!std::isfinite(ph)||pw<=0||ph<=0||
           std::abs(box.left)>.01||std::abs(box.bottom)>.01||
           std::abs(box.right-pw)>.01||std::abs(box.top-ph)>.01)
            return fail(QStringLiteral("Chưa hỗ trợ trang xoay hoặc trang có gốc tọa độ khác 0."));
        originalCount=FPDFPage_CountObjects(pg.p);
        if(originalCount<0||originalCount>50000)return fail(QStringLiteral("Trang quá phức tạp."));
        {Text text{FPDFText_LoadPage(pg.p)};if(!text.p)return fail(QStringLiteral("Không đọc được lớp chữ."));originalText=texts(pg.p,text.p);}
        FPDF_PAGEOBJECT object=nullptr;
        for(int i=0;i<originalCount;++i){
            auto candidate=FPDFPage_GetObject(pg.p,i);
            if(!candidate||FPDFPageObj_GetType(candidate)!=FPDF_PAGEOBJ_IMAGE)continue;
            ++originalImages;
            if(!moving)continue;
            float l=0,b=0,r=0,t=0;
            if(!FPDFPageObj_GetBounds(candidate,&l,&b,&r,&t))continue;
            const double sx=selected->x()*pw,sy=(1-selected->y())*ph;
            if(sx>=l&&sx<=r&&sy>=b&&sy<=t){
                if(object)return fail(QStringLiteral("Có nhiều ảnh chồng nhau tại vị trí chọn."));
                object=candidate;selectedIndex=i;
            }
        }
        if(deleting){
            if(!object||!FPDFPage_RemoveObject(pg.p,object))
                return fail(QStringLiteral("Không tìm thấy hoặc không xóa được ảnh độc lập ở vị trí chọn."));
            FPDFPageObj_Destroy(object);
            if(!FPDFPage_GenerateContent(pg.p))return fail(QStringLiteral("Không cập nhật được nội dung trang."));
        }else{
        if(moving){
            if(!object)return fail(QStringLiteral("Không tìm thấy ảnh độc lập ở vị trí chọn."));
            FS_MATRIX matrix{};
            if(!FPDFPageObj_GetMatrix(object,&matrix)||!std::isfinite(matrix.a)||!std::isfinite(matrix.d)||
                matrix.a<=0||matrix.d<=0||std::abs(matrix.b)>.0001||std::abs(matrix.c)>.0001)
                return fail(QStringLiteral("Chưa hỗ trợ chỉnh ảnh xoay, nghiêng hoặc lật."));
            if(replacing){
                // Fit the new image inside the original rectangle, retaining
                // its center, and create a separate image resource below.
                const double fit=qMin(double(matrix.a)/image.width(),double(matrix.d)/image.height());
                w=image.width()*fit;h=image.height()*fit;
                center=QPointF((matrix.e+matrix.a/2.0)/pw,1-(matrix.f+matrix.d/2.0)/ph);
                if(!std::isfinite(center.x())||!std::isfinite(center.y()))
                    return fail(QStringLiteral("Vị trí ảnh gốc không hợp lệ."));
            }else{
                w=widthPercent==0?double(matrix.a):pw*widthPercent/100;
                h=w*matrix.d/matrix.a;
            }
        }else{
            w=pw*widthPercent/100;h=w*image.height()/image.width();
        }
        const double scale=qMin(1.0,qMin(pw/w,ph/h));w*=scale;h*=scale;
        if(!std::isfinite(w)||!std::isfinite(h)||w<=0||h<=0)return fail(QStringLiteral("Kích thước ảnh không hợp lệ."));
        x=qBound(0.0,center.x()*pw-w/2,qMax(0.0,pw-w));
        y=qBound(0.0,(1-center.y())*ph-h/2,qMax(0.0,ph-h));
        const auto oldObject=object;
        if(!moving||replacing){
            object=FPDFPageObj_NewImageObj(doc.p);
            if(!object)return fail(QStringLiteral("Không tạo được đối tượng ảnh."));
            // PDFium copies the supplied BGRA bitmap into the image object.
            auto bitmap=FPDFBitmap_CreateEx(image.width(),image.height(),FPDFBitmap_BGRA,
                const_cast<uchar*>(image.constBits()),image.bytesPerLine());
            if(!bitmap){FPDFPageObj_Destroy(object);return fail(QStringLiteral("Không tạo được bitmap."));}
            const bool set=FPDFImageObj_SetBitmap(nullptr,0,object,bitmap);
            FPDFBitmap_Destroy(bitmap);
            if(!set){FPDFPageObj_Destroy(object);return fail(QStringLiteral("Không đọc được nội dung ảnh."));}
        }
        if(!FPDFImageObj_SetMatrix(object,w,0,0,h,x,y)){
            if(!moving||replacing)FPDFPageObj_Destroy(object);
            return fail(QStringLiteral("Không đặt được ảnh."));
        }
        if(replacing){
            if(!FPDFPage_RemoveObject(pg.p,oldObject)){
                FPDFPageObj_Destroy(object);
                return fail(QStringLiteral("Không tách được ảnh cũ."));
            }
            FPDFPageObj_Destroy(oldObject);
            // PDFium 8179 API transfers ownership even if insertion fails.
            if(!FPDFPage_InsertObjectAtIndex(pg.p,object,size_t(selectedIndex)))
                return fail(QStringLiteral("Không chèn được ảnh tại lớp cũ."));
        }else if(!moving)FPDFPage_InsertObject(pg.p,object);
        if(!FPDFPage_GenerateContent(pg.p))return fail(QStringLiteral("Không cập nhật được nội dung trang."));
        }
    }
    QTemporaryDir temp(QDir(target.absolutePath()).filePath(QStringLiteral("~dung-image-XXXXXX")));
    if(!temp.isValid())return fail(QStringLiteral("Không tạo được thư mục tạm."));
    const auto path=temp.filePath(QStringLiteral("image.pdf"));QFile out(path);
    if(!out.open(QIODevice::WriteOnly))return fail(QStringLiteral("Không ghi được PDF."));
    Writer writer(&out);const bool saved=FPDF_SaveAsCopy(doc.p,&writer,0)&&out.flush();out.close();
    if(!saved||out.error()!=QFileDevice::NoError)return fail(QStringLiteral("Không lưu được PDF."));
    QFile check(path);
    if(!check.open(QIODevice::ReadOnly)||check.size()>256LL*1024*1024)return fail(QStringLiteral("Không đọc lại được PDF."));
    const auto data=check.readAll();check.close();
    {
        Doc verify{FPDF_LoadMemDocument64(data.constData(),size_t(data.size()),nullptr)};
        if(!verify.p||FPDF_GetPageCount(verify.p)!=pages)return fail(QStringLiteral("Số trang sau khi lưu không khớp."));
        Page pg{FPDF_LoadPage(verify.p,page-1)};
        if(!pg.p||FPDFPage_CountObjects(pg.p)!=originalCount+(deleting?-1:moving?0:1))return fail(QStringLiteral("Không xác minh được số đối tượng."));
        Text text{FPDFText_LoadPage(pg.p)};
        if(!text.p||texts(pg.p,text.p)!=originalText)return fail(QStringLiteral("Lớp chữ sau khi lưu không khớp."));
        int found=0,images=0;
        for(int i=0;i<FPDFPage_CountObjects(pg.p);++i){
            auto obj=FPDFPage_GetObject(pg.p,i);
            if(!obj||FPDFPageObj_GetType(obj)!=FPDF_PAGEOBJ_IMAGE)continue;
            ++images;
            if(deleting)continue;
            float l=0,b=0,r=0,t=0;
            if(FPDFPageObj_GetBounds(obj,&l,&b,&r,&t)&&std::abs(l-x)<.1&&std::abs(b-y)<.1&&
                std::abs(r-x-w)<.1&&std::abs(t-y-h)<.1){
                if(replacing){
                    unsigned int iw=0,ih=0;
                    if(!FPDFImageObj_GetImagePixelSize(obj,&iw,&ih)||iw!=unsigned(image.width())||
                        ih!=unsigned(image.height())||i!=selectedIndex)continue;
                }
                ++found;
            }
        }
        if((!deleting&&found!=1)||images!=originalImages+(deleting?-1:moving?0:1))return fail(QStringLiteral("Không xác minh được vị trí ảnh sau khi lưu."));
    }
    const auto inf=dungpdf::info(path);
    if(!inf.ok||inf.pages!=pages||dungpdf::fingerprint(source)!=expectedSource||
       QFileInfo::exists(dest)||QFileInfo(dest).isSymLink()||!QFile::rename(path,dest))
        return fail(QStringLiteral("Không xác minh hoặc công bố được PDF mới."));
    dungpdf::Result r;r.ok=true;r.files<<target.absoluteFilePath();
    r.warnings<<(deleting?QStringLiteral("Đã xóa đối tượng ảnh khỏi trang. Không dùng tính năng này để xóa thông tin mật an toàn."):QStringLiteral("Ảnh nằm trên nội dung hiện có; hãy kiểm tra bố cục. Đây không phải xóa thông tin mật."));
    return r;
#endif
}
dungpdf::Result insertImage(const QString& source,int page,const QString& imagePath,QPointF center,
                           double widthPercent,const QByteArray& expectedSource,const QString& dest){
    return editImage(source,page,imagePath,std::nullopt,center,widthPercent,expectedSource,dest);
}
dungpdf::Result moveImage(const QString& source,int page,QPointF selected,QPointF center,
                          double widthPercent,const QByteArray& expectedSource,const QString& dest){
    return editImage(source,page,QString(),selected,center,widthPercent,expectedSource,dest);
}
dungpdf::Result replaceImage(const QString& source,int page,QPointF selected,const QString& imagePath,
                             const QByteArray& expectedSource,const QString& dest){
    if(imagePath.isEmpty())return fail(QStringLiteral("Hãy chọn ảnh thay thế."));
    return editImage(source,page,imagePath,selected,selected,0,expectedSource,dest);
}
dungpdf::Result removeImage(const QString& source,int page,QPointF selected,
                            const QByteArray& expectedSource,const QString& dest){
    return editImage(source,page,QString(),selected,selected,0,expectedSource,dest,true);
}
// All text targets refer to the original immutable page. Resolve them
// before any mutation, so length changes cannot shift subsequent targets.
#ifdef DUNG_HAVE_PDFIUM_EDIT
static dungpdf::Result renderDraftDocument(FPDF_DOCUMENT document,int page,QSize pixels,QRect region,QImage* preview){
    if(!document||page<1||page>FPDF_GetPageCount(document))return fail(QStringLiteral("Trang xem trước không hợp lệ."));
    Page pg{FPDF_LoadPage(document,page-1)};
    if(!pg.p)return fail(QStringLiteral("Không mở được trang xem trước."));
    const QRect full(QPoint(0,0),pixels);
    if(region.isNull())region=full;
    if(region.isEmpty()||!full.contains(region))return fail(QStringLiteral("Vùng render PDF không hợp lệ."));
    QImage img(region.size(),QImage::Format_RGB32);
    if(img.isNull())return fail(QStringLiteral("Không tạo được ảnh xem trước."));
    img.fill(Qt::white);
    auto bitmap=FPDFBitmap_CreateEx(img.width(),img.height(),FPDFBitmap_BGRx,img.bits(),img.bytesPerLine());
    if(!bitmap)return fail(QStringLiteral("Không tạo được bitmap."));
    FPDF_RenderPageBitmap(bitmap,pg.p,-region.x(),-region.y(),pixels.width(),pixels.height(),0,FPDF_ANNOT);
    FPDFBitmap_Destroy(bitmap);
    *preview=std::move(img);
    dungpdf::Result ok;ok.ok=true;return ok;
}
#endif
#ifdef DUNG_HAVE_PDFIUM_EDIT
// Fast path only for one already-staged image on an otherwise identical
// journal. Resolve its verified object index using the preceding bounds,
// not the original click coordinates (which no longer match a moved image).
static bool updateDraftImage(DraftDocument& draft,const ObjectChanges& batch){
    if(!draft.document||draft.changes.images.size()!=batch.images.size()||
       draft.changes.text.size()!=batch.text.size())return false;
    ObjectChanges comparable=batch;
    int changed=-1;
    for(qsizetype i=0;i<batch.images.size();++i){
        const auto& old=draft.changes.images[i];const auto& next=batch.images[i];
        if(old.page!=next.page||old.selected!=next.selected)return false;
        if(old.bounds!=next.bounds){
            if(changed>=0)return false;
            changed=int(i);comparable.images[i].bounds=old.bounds;
        }
    }
    if(changed<0||!sameJournal(draft.changes,comparable))return false;
    const auto old=draft.changes.images[changed];const auto next=batch.images[changed];
    const auto targets=draft.imageTargets.value(old.page);
    int index=-1;
    for(auto it=targets.cbegin();it!=targets.cend();++it)if(it.value()==old.bounds){
        if(index>=0)return false;
        index=it.key();
    }
    if(index<0)return false;
    // Every operation below is under the shared PDFium lock. Invalidate
    // a partially mutated draft only after the page handle has closed.
    bool mutated=false,ok=false;
    {
        Page pg{FPDF_LoadPage(draft.document,old.page-1)};
        if(!pg.p||index>=FPDFPage_CountObjects(pg.p))return false;
        const double w=FPDF_GetPageWidthF(pg.p),h=FPDF_GetPageHeightF(pg.p);
        auto object=FPDFPage_GetObject(pg.p,index);FS_MATRIX m{};
        if(!object||FPDFPageObj_GetType(object)!=FPDF_PAGEOBJ_IMAGE||
           !FPDFPageObj_GetMatrix(object,&m)||!std::isfinite(w)||!std::isfinite(h)||w<=0||h<=0||
           std::abs(m.a-old.bounds.width()*w)>.1||std::abs(m.d-old.bounds.height()*h)>.1||
           std::abs(m.e-old.bounds.x()*w)>.1||std::abs(m.f-(1-old.bounds.bottom())*h)>.1||
           std::abs(m.b)>.0001||std::abs(m.c)>.0001||m.a<=0||m.d<=0)return false;
        const auto r=next.bounds;
        if(std::abs((r.width()*w)/(r.height()*h)-m.a/m.d)>.001)return false;
        mutated=true;
        ok=FPDFImageObj_SetMatrix(object,r.width()*w,0,0,r.height()*h,r.x()*w,(1-r.bottom())*h)&&FPDFPage_GenerateContent(pg.p);
    }
    if(ok){
        Page pg{FPDF_LoadPage(draft.document,old.page-1)};
        const auto r=next.bounds;
        auto object=pg.p&&index<FPDFPage_CountObjects(pg.p)?FPDFPage_GetObject(pg.p,index):nullptr;
        FS_MATRIX m{};
        const double w=pg.p?FPDF_GetPageWidthF(pg.p):0,h=pg.p?FPDF_GetPageHeightF(pg.p):0;
        ok=object&&FPDFPageObj_GetType(object)==FPDF_PAGEOBJ_IMAGE&&FPDFPageObj_GetMatrix(object,&m)&&
           std::abs(m.a-r.width()*w)<=.1&&std::abs(m.d-r.height()*h)<=.1&&
           std::abs(m.e-r.x()*w)<=.1&&std::abs(m.f-(1-r.bottom())*h)<=.1&&
           std::abs(m.b)<=.0001&&std::abs(m.c)<=.0001;
    }
    if(!ok){if(mutated)draft.clear();return false;}
    draft.imageTargets[old.page][index]=next.bounds;
    draft.changes=batch;++draft.updates;
    return true;
}
// Change only one already resolved text object. The immutable source
// selection stays unchanged; the expected page text is verified before
// and after mutation. Never reuse an uncertain partially changed draft.
static bool updateDraftText(DraftDocument& draft,const ObjectChanges& batch){
    if(!draft.document||draft.changes.text.size()!=batch.text.size()||
       draft.changes.images.size()!=batch.images.size())return false;
    ObjectChanges comparable=batch;
    int changed=-1;
    for(qsizetype i=0;i<batch.text.size();++i){
        const auto& old=draft.changes.text[i];const auto& next=batch.text[i];
        if(old.page!=next.page||old.oldText!=next.oldText||old.selected!=next.selected)return false;
        if(old.newText!=next.newText){
            if(changed>=0)return false;
            changed=int(i);comparable.text[i].newText=old.newText;
        }
    }
    if(changed<0||!sameJournal(draft.changes,comparable))return false;
    const auto& old=draft.changes.text[changed];const auto& next=batch.text[changed];
    int ordinal=0;
    for(int i=0;i<changed;++i)if(batch.text[i].page==old.page)++ordinal;
    const auto targets=draft.textTargets.value(old.page);
    if(ordinal>=targets.size())return false;
    const int index=targets[ordinal];
    auto expected=draft.expectedText.value(old.page);
    if(index<0||index>=expected.size()||expected[index]!=old.newText.normalized(QString::NormalizationForm_C))return false;
    const auto value=next.newText.normalized(QString::NormalizationForm_C);
    bool mutated=false,ok=false;
    {
        Page pg{FPDF_LoadPage(draft.document,old.page-1)};
        if(!pg.p)return false;
        FPDF_PAGEOBJECT target=nullptr;
        {
            Text tp{FPDFText_LoadPage(pg.p)};
            if(!tp.p||texts(pg.p,tp.p)!=expected)return false;
            int ordinal=0;
            for(int i=0;i<FPDFPage_CountObjects(pg.p);++i){
                auto object=FPDFPage_GetObject(pg.p,i);
                if(object&&FPDFPageObj_GetType(object)==FPDF_PAGEOBJ_TEXT&&ordinal++==index){target=object;break;}
            }
        }
        if(!target||FPDFTextObj_GetTextRenderMode(target)!=FPDF_TEXTRENDERMODE_FILL)return false;
        mutated=true;
        ok=FPDFText_SetText(target,reinterpret_cast<FPDF_WIDESTRING>(value.utf16()))&&FPDFPage_GenerateContent(pg.p);
    }
    expected[index]=value;
    if(ok){
        Page pg{FPDF_LoadPage(draft.document,old.page-1)};
        if(!pg.p)ok=false;
        else{
            Text tp{FPDFText_LoadPage(pg.p)};
            ok=tp.p&&texts(pg.p,tp.p)==expected;
        }
    }
    if(!ok){if(mutated)draft.clear();return false;}
    draft.expectedText[old.page]=expected;
    draft.changes=batch;++draft.updates;
    return true;
}
#endif
static dungpdf::Result changeTextBatch(const QString& source,const ObjectChanges& batch,
    const QString& dest,const QByteArray& expectedSource,int previewPage=0,QSize pixels={},QImage* preview=nullptr,const QByteArray* memory=nullptr,QRect region={},void* retainedDraft=nullptr){
#ifndef DUNG_HAVE_PDFIUM_EDIT
    return fail(QStringLiteral("Bản cài chưa có PDFium Editing SDK."));
#else
    if((batch.isEmpty()&&!preview)||batch.size()>256)return fail(QStringLiteral("Phiên sửa phải có 1–256 đối tượng."));
    QMap<int,QVector<TextChange>> byPage;
    QMap<int,QVector<ImageChange>> imagesByPage;
    QMap<int,QVector<QPointF>> deletionsByPage;
    QMap<int,QVector<ObjectChanges::ImageAsset>> assetsByPage;
    if(batch.assetBytes()>64LL*1024*1024)return fail(QStringLiteral("Dữ liệu ảnh vượt giới hạn 64 MiB."));
    for(const auto& asset:batch.assets){
        if(asset.page<1||asset.pixels.isNull()||asset.pixels.format()!=QImage::Format_ARGB32||qint64(asset.pixels.width())*asset.pixels.height()>16000000||
           (asset.selected&&!QRectF(0,0,1,1).contains(*asset.selected))||!QRectF(0,0,1,1).contains(asset.center)||
           !std::isfinite(asset.widthPercent)||asset.widthPercent<5||asset.widthPercent>100)return fail(QStringLiteral("Dữ liệu ảnh hoặc vị trí không hợp lệ."));
        assetsByPage[asset.page].append(asset);byPage[asset.page];
    }
    for(const auto& deletion:batch.deletedImages){
        if(deletion.page<1||!QRectF(0,0,1,1).contains(deletion.selected))return fail(QStringLiteral("Vị trí xóa ảnh không hợp lệ."));
        deletionsByPage[deletion.page].append(deletion.selected);byPage[deletion.page];
    }
    for(const auto& change:batch.images){
        if(change.page<1||!QRectF(0,0,1,1).contains(change.selected)||change.bounds.isEmpty()||!QRectF(0,0,1,1).contains(change.bounds))return fail(QStringLiteral("Vị trí ảnh không hợp lệ."));
        imagesByPage[change.page].append(change);byPage[change.page];
    }
    for(auto change:batch.text){
        change.newText=change.newText.normalized(QString::NormalizationForm_C);
        const auto selected=change.selected;
        if(change.page<1||(selected&&(!std::isfinite(selected->x())||!std::isfinite(selected->y())||
            selected->x()<0||selected->x()>1||selected->y()<0||selected->y()>1)))
            return fail(QStringLiteral("Vị trí chọn chữ không hợp lệ."));
        if((change.oldText==change.newText&&!change.fillColor.isValid()&&change.scale==1.0)||!editableText(change.oldText)||!editableText(change.newText)||
           (change.fillColor.isValid()&&change.fillColor.alpha()!=255)||!std::isfinite(change.scale)||change.scale<.5||change.scale>2.)
            return fail(QStringLiteral("Chọn một đoạn chữ in được trên một dòng (tối đa 500 ký tự)."));
        byPage[change.page].append(change);
    }
    const QFileInfo target(dest);
    if(!preview&&(target.exists()||target.isSymLink()||!QDir(target.absolutePath()).exists()))
        return fail(QStringLiteral("Chọn tên tệp mới."));
    if(preview&&(previewPage<1||pixels.isEmpty()||pixels.width()>4096||pixels.height()>4096||
                 qint64(pixels.width())*pixels.height()>16000000))
        return fail(QStringLiteral("Kích thước xem trước không hợp lệ."));
    if(preview&&!region.isNull()&&(region.isEmpty()||!QRect(QPoint(0,0),pixels).contains(region)))
        return fail(QStringLiteral("Vùng render PDF không hợp lệ."));
    QByteArray bytes;
    if(memory&&preview){
        bytes=*memory; // implicit sharing of the immutable verified source
    }else{
        QFile input(source);
        if(!input.open(QIODevice::ReadOnly)||input.size()<=0||input.size()>128LL*1024*1024)return fail(QStringLiteral("Nguồn không hợp lệ hoặc vượt 128 MiB."));
        bytes=input.readAll();
        if(input.error()!=QFileDevice::NoError||bytes.size()!=input.size())return fail(QStringLiteral("Không đọc đủ PDF."));
        if(!expectedSource.isEmpty()&&(expectedSource.size()!=32||
           QCryptographicHash::hash(bytes,QCryptographicHash::Sha256)!=expectedSource))
            return fail(QStringLiteral("PDF nguồn đã thay đổi. Hãy chọn lại chữ."));
    }
    if(bytes.isEmpty()||bytes.size()>128LL*1024*1024)return fail(QStringLiteral("Nguồn PDF trong RAM không hợp lệ."));
    QMutexLocker lock(&mutex);Session session;
    auto* draft=memory&&preview?static_cast<DraftDocument*>(retainedDraft):nullptr;
    if(draft&&draft->document&&sameJournal(draft->changes,batch)){
        const auto result=renderDraftDocument(draft->document,previewPage,pixels,region,preview);
        if(result.ok)++draft->hits;
        return result;
    }
    if(draft&&(updateDraftImage(*draft,batch)||updateDraftText(*draft,batch))){
        const auto result=renderDraftDocument(draft->document,previewPage,pixels,region,preview);
        return result;
    }
    Doc doc{FPDF_LoadMemDocument64(bytes.constData(),size_t(bytes.size()),nullptr)};
    if(!doc.p)return fail(QStringLiteral("Không mở được PDF."));
    if(FPDF_GetSecurityHandlerRevision(doc.p)!=-1||FPDF_GetSignatureCount(doc.p)!=0||FPDF_GetFormType(doc.p)!=FORMTYPE_NONE)
        return fail(QStringLiteral("Chưa hỗ trợ PDF mã hóa, chữ ký số hoặc form khi sửa chữ."));
    const int pages=FPDF_GetPageCount(doc.p);
    if((!byPage.isEmpty()&&byPage.lastKey()>pages)||(preview&&previewPage>pages))return fail(QStringLiteral("Trang không hợp lệ."));
    QMap<int,QStringList> expectedPages;
    QMap<int,QVector<int>> textTargets;
    QMap<int,QMap<int,QColor>> expectedColors;
    QMap<int,QMap<int,FS_MATRIX>> expectedTextMatrices;
    QMap<int,QMap<int,QRectF>> expectedImages;
    QMap<int,int> expectedImageCounts;
    QMap<int,QMap<int,QSize>> expectedImageSizes;
    for(auto it=byPage.cbegin();it!=byPage.cend();++it){
        Page pg{FPDF_LoadPage(doc.p,it.key()-1)};
        if(!pg.p)return fail(QStringLiteral("Không đọc được trang."));
        QStringList expected;
        QVector<FPDF_PAGEOBJECT> objects;
        const double pw=FPDF_GetPageWidthF(pg.p),ph=FPDF_GetPageHeightF(pg.p);
        FS_RECTF box{};
        const bool locate=FPDFPage_GetRotation(pg.p)==0&&FPDF_GetPageBoundingBox(pg.p,&box)&&
            std::isfinite(pw)&&std::isfinite(ph)&&pw>0&&ph>0&&std::abs(box.left)<.01&&std::abs(box.bottom)<.01&&
            std::abs(box.right-pw)<.01&&std::abs(box.top-ph)<.01;
        {
            Text tp{FPDFText_LoadPage(pg.p)};
            if(!tp.p)return fail(QStringLiteral("Không đọc được chữ."));
            const int count=FPDFPage_CountObjects(pg.p);
            if(count<0||count>50000)return fail(QStringLiteral("Trang quá phức tạp."));
            for(int i=0;i<count;++i){
                auto o=FPDFPage_GetObject(pg.p,i);
                if(o&&FPDFPageObj_GetType(o)==FPDF_PAGEOBJ_TEXT){objects.append(o);expected<<readText(o,tp.p);}
            }
        }
        QMap<int,QString> replacements;
        QMap<int,QColor> colors;
        QMap<int,double> scales;
        for(const auto& change:it.value()){
            int found=-1;
            for(int i=0;i<objects.size();++i){
                if(expected[i]!=change.oldText)continue;
                auto o=objects[i];
                if(change.selected&&locate){
                    float l=0,b=0,r=0,t=0;
                    const double x=change.selected->x()*pw,y=(1-change.selected->y())*ph;
                    if(!FPDFPageObj_GetBounds(o,&l,&b,&r,&t)||x<l||x>r||y<b||y>t)continue;
                }
                if(found>=0||FPDFTextObj_GetTextRenderMode(o)!=FPDF_TEXTRENDERMODE_FILL)
                    return fail(QStringLiteral("Chữ trùng lặp hoặc chế độ vẽ chưa hỗ trợ."));
                found=i;
            }
            if(found<0||replacements.contains(found))
                return fail(QStringLiteral("Chọn đúng một đối tượng chữ nguyên vẹn, không sửa trùng đối tượng."));
            replacements.insert(found,change.newText);
            if(change.fillColor.isValid())colors.insert(found,change.fillColor);
            if(change.scale!=1.)scales.insert(found,change.scale);
            textTargets[it.key()].append(found);
        }
        for(auto replacement=replacements.cbegin();replacement!=replacements.cend();++replacement){
            const auto& value=replacement.value();
            if(expected[replacement.key()]!=value){
                auto original=objects[replacement.key()];
                // Keep the original font whenever the new glyphs round-trip.
                const bool set=FPDFText_SetText(original,reinterpret_cast<FPDF_WIDESTRING>(value.utf16()));
                bool verified=false;
                if(set){Text check{FPDFText_LoadPage(pg.p)};verified=check.p&&readText(original,check.p)==value;}
                if(!verified){
                    auto substitute=fallbackLatinText(doc.p,original,value);
                    if(!substitute)return fail(QStringLiteral("Font gốc thiếu ký tự và chưa có font thay thế phù hợp."));
                    int objectIndex=-1;
                    for(int k=0;k<FPDFPage_CountObjects(pg.p);++k)
                        if(FPDFPage_GetObject(pg.p,k)==original){objectIndex=k;break;}
                    if(objectIndex<0||!FPDFPage_RemoveObject(pg.p,original)){
                        FPDFPageObj_Destroy(substitute);return fail(QStringLiteral("Không thay được font đối tượng."));
                    }
                    FPDFPageObj_Destroy(original);
                    if(!FPDFPage_InsertObjectAtIndex(pg.p,substitute,size_t(objectIndex))){
                        FPDFPageObj_Destroy(substitute);return fail(QStringLiteral("Không giữ được thứ tự lớp chữ."));
                    }
                    objects[replacement.key()]=substitute;
                }
            }
            expected[replacement.key()]=value;
        }
        for(auto color=colors.cbegin();color!=colors.cend();++color){
            const auto c=color.value();
            if(!FPDFPageObj_SetFillColor(objects[color.key()],c.red(),c.green(),c.blue(),255))
                return fail(QStringLiteral("Không đổi được màu chữ PDF."));
        }
        expectedColors.insert(it.key(),colors);
        QMap<int,FS_MATRIX> matrices;
        for(auto size=scales.cbegin();size!=scales.cend();++size){
            auto object=objects[size.key()];FS_MATRIX m{};
            if(!FPDFPageObj_GetMatrix(object,&m)||!std::isfinite(m.a)||!std::isfinite(m.d)||m.a<=0||m.d<=0||std::abs(m.b)>.0001||std::abs(m.c)>.0001)
                return fail(QStringLiteral("Chưa hỗ trợ đổi cỡ chữ xoay hoặc nghiêng."));
            m.a*=size.value();m.b*=size.value();m.c*=size.value();m.d*=size.value();
            if(!FPDFPageObj_SetMatrix(object,&m))return fail(QStringLiteral("Không đổi được cỡ chữ PDF."));
            matrices.insert(size.key(),m);
        }
        expectedTextMatrices.insert(it.key(),matrices);
        QMap<int,QRectF> imageTargets;
        const auto imageChanges=imagesByPage.value(it.key());
        if((!imageChanges.isEmpty()||deletionsByPage.contains(it.key())||assetsByPage.contains(it.key()))&&!locate)return fail(QStringLiteral("Chưa hỗ trợ ảnh trên trang xoay hoặc lệch gốc."));
        for(const auto& change:imageChanges){
            int found=-1;
            for(int i=0;i<FPDFPage_CountObjects(pg.p);++i){
                auto o=FPDFPage_GetObject(pg.p,i);
                if(!o||FPDFPageObj_GetType(o)!=FPDF_PAGEOBJ_IMAGE)continue;
                float l=0,b=0,r=0,t=0;
                if(!FPDFPageObj_GetBounds(o,&l,&b,&r,&t))continue;
                if(!QRectF(l/pw,1-t/ph,(r-l)/pw,(t-b)/ph).contains(change.selected))continue;
                if(found>=0)return fail(QStringLiteral("Nhiều ảnh chồng nhau tại vị trí gốc."));
                found=i;
            }
            if(found<0||imageTargets.contains(found))return fail(QStringLiteral("Không xác định được ảnh gốc duy nhất."));
            auto o=FPDFPage_GetObject(pg.p,found);
            FS_MATRIX m{};
            if(!FPDFPageObj_GetMatrix(o,&m)||!std::isfinite(m.a)||!std::isfinite(m.d)||m.a<=0||m.d<=0||
                std::abs(m.b)>.0001||std::abs(m.c)>.0001)return fail(QStringLiteral("Chưa hỗ trợ biến đổi ảnh xoay hoặc lật."));
            const auto r=change.bounds;
            if(std::abs((r.width()*pw)/(r.height()*ph)-m.a/m.d)>.001)
                return fail(QStringLiteral("Tỷ lệ ảnh thay đổi không hợp lệ."));
            imageTargets.insert(found,r);
        }
        QSet<int> removed;
        int originalImages=0;
        for(int i=0;i<FPDFPage_CountObjects(pg.p);++i){
            auto o=FPDFPage_GetObject(pg.p,i);
            if(o&&FPDFPageObj_GetType(o)==FPDF_PAGEOBJ_IMAGE)++originalImages;
        }
        for(const auto& point:deletionsByPage.value(it.key())){
            int found=-1;
            for(int i=0;i<FPDFPage_CountObjects(pg.p);++i){
                auto o=FPDFPage_GetObject(pg.p,i);
                if(!o||FPDFPageObj_GetType(o)!=FPDF_PAGEOBJ_IMAGE)continue;
                float l=0,b=0,r=0,t=0;
                if(!FPDFPageObj_GetBounds(o,&l,&b,&r,&t))continue;
                if(!QRectF(l/pw,1-t/ph,(r-l)/pw,(t-b)/ph).contains(point))continue;
                if(found>=0)return fail(QStringLiteral("Nhiều ảnh chồng nhau tại vị trí xóa."));
                found=i;
            }
            if(found<0||removed.contains(found)||imageTargets.contains(found))return fail(QStringLiteral("Không xác định được ảnh xóa duy nhất."));
            removed.insert(found);
        }
        struct AssetPlacement {int index;QRectF bounds;QImage pixels;};
        QVector<AssetPlacement> placements;
        QSet<int> replaced;
        for(const auto& asset:assetsByPage.value(it.key())){
            int index=-1;double w=pw*asset.widthPercent/100,h=w*asset.pixels.height()/asset.pixels.width();
            QPointF center=asset.center;
            if(asset.selected){
                for(int i=0;i<FPDFPage_CountObjects(pg.p);++i){
                    auto object=FPDFPage_GetObject(pg.p,i);
                    if(!object||FPDFPageObj_GetType(object)!=FPDF_PAGEOBJ_IMAGE)continue;
                    float l=0,b=0,r=0,t=0;
                    if(!FPDFPageObj_GetBounds(object,&l,&b,&r,&t)||!QRectF(l/pw,1-t/ph,(r-l)/pw,(t-b)/ph).contains(*asset.selected))continue;
                    if(index>=0)return fail(QStringLiteral("Có nhiều ảnh chồng nhau tại vị trí thay thế."));
                    index=i;
                }
                if(index<0||removed.contains(index)||replaced.contains(index)||imageTargets.contains(index))return fail(QStringLiteral("Ảnh thay thế bị trùng thao tác hoặc không tồn tại."));
                FS_MATRIX m{};
                if(!FPDFPageObj_GetMatrix(FPDFPage_GetObject(pg.p,index),&m)||m.a<=0||m.d<=0||
                    std::abs(m.b)>.0001||std::abs(m.c)>.0001)return fail(QStringLiteral("Ảnh gốc không hỗ trợ thay thế."));
                const double fit=qMin(double(m.a)/asset.pixels.width(),double(m.d)/asset.pixels.height());
                w=asset.pixels.width()*fit;h=asset.pixels.height()*fit;
                center=QPointF((m.e+m.a/2.)/pw,1-(m.f+m.d/2.)/ph);
                replaced.insert(index);
            }
            const double scale=qMin(1.,qMin(pw/w,ph/h));w*=scale;h*=scale;
            if(!std::isfinite(w)||!std::isfinite(h)||w<=0||h<=0||!std::isfinite(center.x())||!std::isfinite(center.y()))return fail(QStringLiteral("Kích thước ảnh không hợp lệ."));
            const double x=qBound(0.,center.x()-w/(2*pw),qMax(0.,1-w/pw));
            const double y=qBound(0.,center.y()-h/(2*ph),qMax(0.,1-h/ph));
            QRectF bounds(x,y,w/pw,h/ph);
            if(!asset.overrideBounds.isNull()){
                const auto r=asset.overrideBounds;
                if(r.isEmpty()||!QRectF(0,0,1,1).contains(r)||
                   std::abs((r.width()*pw)/(r.height()*ph)-double(asset.pixels.width())/asset.pixels.height())>.001)
                    return fail(QStringLiteral("Biến đổi ảnh chèn hoặc thay thế không hợp lệ."));
                bounds=r;
            }
            placements.append({index,bounds,asset.pixels});
        }
        for(auto image=imageTargets.cbegin();image!=imageTargets.cend();++image){
            const auto r=image.value();
            if(!FPDFImageObj_SetMatrix(FPDFPage_GetObject(pg.p,image.key()),r.width()*pw,0,0,r.height()*ph,r.x()*pw,(1-r.bottom())*ph))
                return fail(QStringLiteral("Không cập nhật được ảnh."));
        }
        // Remove from highest index to preserve original target indices.
        for(int i=FPDFPage_CountObjects(pg.p)-1;i>=0;--i)if(removed.contains(i)){
            auto object=FPDFPage_GetObject(pg.p,i);
            if(!object||!FPDFPage_RemoveObject(pg.p,object))return fail(QStringLiteral("Không xóa được ảnh."));
            FPDFPageObj_Destroy(object);
        }
        QMap<int,QRectF> shifted;
        for(auto image=imageTargets.cbegin();image!=imageTargets.cend();++image){
            int index=image.key();
            for(int deleted:removed)if(deleted<image.key())--index;
            shifted.insert(index,image.value());
        }
        int inserted=0;
        QMap<int,QSize> sizes;
        for(const auto& placement:placements){
            auto object=FPDFPageObj_NewImageObj(doc.p);
            if(!object)return fail(QStringLiteral("Không tạo được đối tượng ảnh."));
            const auto& pixels=placement.pixels;
            auto bitmap=FPDFBitmap_CreateEx(pixels.width(),pixels.height(),FPDFBitmap_BGRA,
                const_cast<uchar*>(pixels.constBits()),pixels.bytesPerLine());
            if(!bitmap){FPDFPageObj_Destroy(object);return fail(QStringLiteral("Không tạo được bitmap."));}
            const bool loaded=FPDFImageObj_SetBitmap(nullptr,0,object,bitmap);
            FPDFBitmap_Destroy(bitmap);
            const auto r=placement.bounds;
            if(!loaded||!FPDFImageObj_SetMatrix(object,r.width()*pw,0,0,r.height()*ph,r.x()*pw,(1-r.bottom())*ph)){
                FPDFPageObj_Destroy(object);return fail(QStringLiteral("Không đặt được ảnh."));
            }
            int index=placement.index;
            if(index>=0){
                for(int deleted:removed)if(deleted<placement.index)--index;
                auto old=FPDFPage_GetObject(pg.p,index);
                if(!old||!FPDFPage_RemoveObject(pg.p,old)){FPDFPageObj_Destroy(object);return fail(QStringLiteral("Không tách được ảnh cũ."));}
                FPDFPageObj_Destroy(old);
                if(!FPDFPage_InsertObjectAtIndex(pg.p,object,size_t(index)))return fail(QStringLiteral("Không giữ được lớp ảnh cũ."));
            }else{
                index=FPDFPage_CountObjects(pg.p);FPDFPage_InsertObject(pg.p,object);++inserted;
            }
            shifted.insert(index,r);sizes.insert(index,pixels.size());
        }
        expectedImages.insert(it.key(),shifted);
        expectedImageSizes.insert(it.key(),sizes);
        expectedImageCounts.insert(it.key(),originalImages-removed.size()+inserted);
        if(!FPDFPage_GenerateContent(pg.p))return fail(QStringLiteral("Không cập nhật được nội dung trang."));
        // Reopen the page after generation to detect unsupported glyphs
        // before displaying a staged preview, as well as after saving.
        expectedPages.insert(it.key(),expected);
    }
    auto verifySizes=[&](FPDF_PAGE page,int number){
        const auto matrices=expectedTextMatrices.value(number);int index=0,verified=0;
        for(int i=0;i<FPDFPage_CountObjects(page);++i){
            auto o=FPDFPage_GetObject(page,i);if(!o||FPDFPageObj_GetType(o)!=FPDF_PAGEOBJ_TEXT)continue;
            if(matrices.contains(index)){
                FS_MATRIX m{};const auto want=matrices.value(index);
                if(!FPDFPageObj_GetMatrix(o,&m)||std::abs(m.a-want.a)>.001||std::abs(m.b-want.b)>.001||std::abs(m.c-want.c)>.001||std::abs(m.d-want.d)>.001||std::abs(m.e-want.e)>.01||std::abs(m.f-want.f)>.01)return false;
                ++verified;
            }
            ++index;
        }
        return verified==matrices.size();
    };
    auto verifyColors=[&](FPDF_PAGE page,int number){
        const auto colors=expectedColors.value(number);
        int index=0,verified=0;
        for(int i=0;i<FPDFPage_CountObjects(page);++i){
            auto o=FPDFPage_GetObject(page,i);
            if(!o||FPDFPageObj_GetType(o)!=FPDF_PAGEOBJ_TEXT)continue;
            if(colors.contains(index)){
                unsigned int r=0,g=0,b=0,a=0;const auto c=colors.value(index);
                if(!FPDFPageObj_GetFillColor(o,&r,&g,&b,&a)||r!=unsigned(c.red())||g!=unsigned(c.green())||b!=unsigned(c.blue())||a!=255)return false;
                ++verified;
            }
            ++index;
        }
        return verified==colors.size();
    };
    auto verifyImages=[&](FPDF_PAGE page,int number){
        int count=0;
        for(int i=0;i<FPDFPage_CountObjects(page);++i){auto o=FPDFPage_GetObject(page,i);if(o&&FPDFPageObj_GetType(o)==FPDF_PAGEOBJ_IMAGE)++count;}
        if(count!=expectedImageCounts.value(number,-1))return false;
        const auto targets=expectedImages.value(number);
        const double w=FPDF_GetPageWidthF(page),h=FPDF_GetPageHeightF(page);
        for(auto it=targets.cbegin();it!=targets.cend();++it){
            if(it.key()<0||it.key()>=FPDFPage_CountObjects(page))return false;
            auto o=FPDFPage_GetObject(page,it.key());
            FS_MATRIX m{};
            if(!o||FPDFPageObj_GetType(o)!=FPDF_PAGEOBJ_IMAGE||!FPDFPageObj_GetMatrix(o,&m))return false;
            const auto size=expectedImageSizes.value(number).value(it.key());
            if(!size.isEmpty()){unsigned int iw=0,ih=0;if(!FPDFImageObj_GetImagePixelSize(o,&iw,&ih)||iw!=unsigned(size.width())||ih!=unsigned(size.height()))return false;}
            const auto r=it.value();
            if(std::abs(m.a-r.width()*w)>.1||std::abs(m.d-r.height()*h)>.1||
               std::abs(m.e-r.x()*w)>.1||std::abs(m.f-(1-r.bottom())*h)>.1)return false;
        }
        return true;
    };
    for(auto it=expectedPages.cbegin();it!=expectedPages.cend();++it){
        Page pg{FPDF_LoadPage(doc.p,it.key()-1)};
        if(!pg.p)return fail(QStringLiteral("Không mở lại được trang đã sửa."));
        Text tp{FPDFText_LoadPage(pg.p)};
        if(!tp.p||texts(pg.p,tp.p)!=it.value()||!verifyImages(pg.p,it.key())||!verifyColors(pg.p,it.key())||!verifySizes(pg.p,it.key()))
            return fail(QStringLiteral("Font gốc không hỗ trợ đủ ký tự mới hoặc chữ không khớp."));
    }
    if(preview){
        auto result=renderDraftDocument(doc.p,previewPage,pixels,region,preview);
        if(!result.ok)return result;
        if(!memory&&!expectedSource.isEmpty()&&dungpdf::fingerprint(source)!=expectedSource)
            return fail(QStringLiteral("PDF nguồn đã thay đổi."));
        // Retain only a successfully validated draft for this immutable source.
        // Failed mutations never replace the previous renderable document.
        if(draft){
            draft->clear();
            draft->changes=batch;draft->imageTargets=expectedImages;draft->textTargets=textTargets;draft->expectedText=expectedPages;draft->document=doc.p;doc.p=nullptr;++draft->builds;
        }
        return result;
    }
    QTemporaryDir temp(QDir(target.absolutePath()).filePath(QStringLiteral("~dung-edit-XXXXXX")));
    if(!temp.isValid())return fail(QStringLiteral("Không tạo được thư mục tạm."));
    const auto path=temp.filePath(QStringLiteral("edited.pdf"));QFile out(path);
    if(!out.open(QIODevice::WriteOnly))return fail(QStringLiteral("Không ghi được PDF."));
    Writer writer(&out);const bool saved=FPDF_SaveAsCopy(doc.p,&writer,0)&&out.flush();out.close();
    if(!saved||out.error()!=QFileDevice::NoError)return fail(QStringLiteral("Không lưu được PDF."));
    QFile check(path);if(!check.open(QIODevice::ReadOnly)||check.size()>256LL*1024*1024)return fail(QStringLiteral("Không đọc lại được PDF."));
    const auto resultBytes=check.readAll();check.close();
    {
        Doc v{FPDF_LoadMemDocument64(resultBytes.constData(),size_t(resultBytes.size()),nullptr)};
        if(!v.p||FPDF_GetPageCount(v.p)!=pages)return fail(QStringLiteral("Bản sửa không đọc lại được."));
        for(auto it=expectedPages.cbegin();it!=expectedPages.cend();++it){
            Page pg{FPDF_LoadPage(v.p,it.key()-1)};if(!pg.p)return fail(QStringLiteral("Không mở lại được trang."));
            Text tp{FPDFText_LoadPage(pg.p)};
            if(!tp.p||texts(pg.p,tp.p)!=it.value()||!verifyImages(pg.p,it.key())||!verifyColors(pg.p,it.key())||!verifySizes(pg.p,it.key()))return fail(QStringLiteral("Đối tượng sau khi mở lại không khớp. PDF nguồn không thay đổi."));
        }
    }
    const auto info=dungpdf::info(path);
    if(!info.ok||info.pages!=pages||(!expectedSource.isEmpty()&&dungpdf::fingerprint(source)!=expectedSource)||
       QFileInfo::exists(dest)||QFileInfo(dest).isSymLink()||!QFile::rename(path,dest))
        return fail(QStringLiteral("Không xác minh hoặc công bố được PDF mới."));
    dungpdf::Result r;r.ok=true;r.files<<target.absoluteFilePath();r.warnings<<QStringLiteral("Kiểm tra bố cục khi độ dài chữ thay đổi.");return r;
#endif
}
bool PreviewSource::load(const QString& source,const QByteArray& expectedSource,QString* error){
    clear();
    auto reject=[&](const QString& message){if(error)*error=message;return false;};
    QFile file(source);
    if(expectedSource.size()!=32||!file.open(QIODevice::ReadOnly)||file.size()<=0||file.size()>128LL*1024*1024)
        return reject(QStringLiteral("Không đọc được nguồn PDF hoặc vượt 128 MiB."));
    auto bytes=file.readAll();
    if(file.error()!=QFileDevice::NoError||bytes.size()!=file.size()||
       QCryptographicHash::hash(bytes,QCryptographicHash::Sha256)!=expectedSource)
        return reject(QStringLiteral("PDF nguồn đã thay đổi."));
#ifdef DUNG_HAVE_PDFIUM_EDIT
    auto native=std::make_shared<NativeReadState>(bytes);
    if(!native->document)return reject(QStringLiteral("Không mở được PDF bằng PDFium."));
    m_native=std::move(native);
#endif
    m_bytes=std::move(bytes);m_path=source;m_identity=expectedSource;
    if(error)error->clear();
    return true;
}
bool PreviewSource::matches(const QString& source,const QByteArray& expectedSource)const{
    return !m_bytes.isEmpty()&&m_path==source&&m_identity==expectedSource;
}
TextPreview PreviewSource::render(const ObjectChanges& changes,int page,QSize pixels)const{
    TextPreview result;
    if(m_bytes.isEmpty()){result.error=QStringLiteral("Chưa có nguồn PDF trong RAM.");return result;}
    const auto status=changeTextBatch(m_path,changes,{},m_identity,page,pixels,&result.image,&m_bytes,{}
#ifdef DUNG_HAVE_PDFIUM_EDIT
        ,m_native?&m_native->draft:nullptr
#endif
    );
    result.error=status.error;
    return result;
}
TextPreview PreviewSource::renderRegion(const ObjectChanges& changes,int page,QSize pixels,QRect region)const{
    TextPreview result;
    if(m_bytes.isEmpty()||region.isEmpty()){result.error=QStringLiteral("Nguồn hoặc vùng render PDF không hợp lệ.");return result;}
    const auto status=changeTextBatch(m_path,changes,{},m_identity,page,pixels,&result.image,&m_bytes,region
#ifdef DUNG_HAVE_PDFIUM_EDIT
        ,m_native?&m_native->draft:nullptr
#endif
    );
    result.error=status.error;return result;
}
dungpdf::Result replacePageObjects(const QString& source,const ObjectChanges& changes,const QString& dest,const QByteArray& expectedSource){
    if(expectedSource.size()!=32)return fail(QStringLiteral("Thiếu định danh phiên PDF."));
    return changeTextBatch(source,changes,dest,expectedSource);
}
TextPreview previewPageObjects(const QString& source,const ObjectChanges& changes,int page,QSize pixels,const QByteArray& expectedSource){
    TextPreview result;
    if(expectedSource.size()!=32){result.error=QStringLiteral("Thiếu định danh phiên PDF.");return result;}
    const auto status=changeTextBatch(source,changes,{},expectedSource,page,pixels,&result.image);
    result.error=status.error;return result;
}
dungpdf::Result replaceObjects(const QString& source,const QVector<TextChange>& changes,const QString& dest,const QByteArray& expectedSource){
    if(expectedSource.size()!=32)return fail(QStringLiteral("Thiếu định danh phiên PDF."));
    return changeTextBatch(source,{changes,{}},dest,expectedSource);
}
TextPreview previewTextChanges(const QString& source,const QVector<TextChange>& changes,int page,QSize pixels,const QByteArray& expectedSource){
    TextPreview result;
    if(expectedSource.size()!=32){result.error=QStringLiteral("Thiếu định danh phiên PDF.");return result;}
    const auto status=changeTextBatch(source,{changes,{}},{},expectedSource,page,pixels,&result.image);
    result.error=status.error;return result;
}
dungpdf::Result replaceObject(const QString& source,int page,const QString& oldText,const QString& replacement,const QString& dest,const QByteArray& expectedSource,std::optional<QPointF> selected){
    return changeTextBatch(source,{{{page,oldText,replacement,selected}},{}},dest,expectedSource);
}
}
