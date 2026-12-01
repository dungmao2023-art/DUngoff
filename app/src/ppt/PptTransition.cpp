// SPDX-License-Identifier: MPL-2.0
#include "PptTransition.h"
#include "../ooxml/Package.h"
#include "model/MotionPath.h"
#include "model/NativeTransition.h"
#include "SlideNavigation.h"
#include "PptxAutomaticPlayback.h"
#include "../tools/filetools/ZipLite.h"
#include "../word/PageMargins.h"
#include <QDir>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QTemporaryDir>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <functional>
#include <algorithm>
#include <QRegularExpression>
#include <QBuffer>
#include <QImageReader>

namespace ppttransition {
namespace {
const QString P = QStringLiteral("http://schemas.openxmlformats.org/presentationml/2006/main");
const QString R = QStringLiteral("http://schemas.openxmlformats.org/officeDocument/2006/relationships");
const QString PR = QStringLiteral("http://schemas.openxmlformats.org/package/2006/relationships");
const QString MC = QStringLiteral("http://schemas.openxmlformats.org/markup-compatibility/2006");
Result fail(const QString& e) { return {false, e}; }
bool read(ft::ZipReader& z, const QString& name, QByteArray* out, QString* error) {
    const auto* e = z.find(name);
    if (!e) { if (error) *error = QStringLiteral("Thiếu mục: ") + name; return false; }
    return z.read(*e, out, error, 32LL * 1024 * 1024);
}
}
QByteArray sourceFingerprint(const QString& source) {
    return dung::ooxml::fingerprint(source);
}
static bool unchanged(const QString& source,const QByteArray& expected) {
    return expected.size()==32 && sourceFingerprint(source)==expected;
}
static Result staleSource() {
    return fail(QStringLiteral("Tệp PPTX nguồn đã thay đổi hoặc không đọc được. Hãy chọn lại; chưa xuất bản sao."));
}
QStringList slideEntries(const QString& source, QString* error) {
    auto bad = [&](const QString& e) { if (error) *error = e; return QStringList{}; };
    if (error) error->clear();
    ft::ZipReader z; QString e;
    if (!z.open(source, &e)) return bad(e);
    QSet<QString> names;
    for (const auto& item : z.entries()) {
        if (names.contains(item.name) || item.name.startsWith(QLatin1String("_xmlsignatures/"), Qt::CaseInsensitive))
            return bad(QStringLiteral("Gói có mục trùng tên hoặc chữ ký số; không chỉnh sửa."));
        names.insert(item.name);
    }
    QByteArray presentation, rels;
    if (!read(z, QStringLiteral("ppt/presentation.xml"), &presentation, &e) ||
        !read(z, QStringLiteral("ppt/_rels/presentation.xml.rels"), &rels, &e)) return bad(e);
    QHash<QString, QString> targets;
    QXmlStreamReader rr(rels);
    while (!rr.atEnd()) {
        rr.readNext();
        if (rr.isDTD()) return bad(QStringLiteral("Không hỗ trợ XML có DTD."));
        if (!rr.isStartElement() || rr.namespaceUri() != PR || rr.name() != QLatin1String("Relationship")) continue;
        const auto a = rr.attributes();
        if (a.value(QStringLiteral("Type")) != R + QStringLiteral("/slide")) continue;
        if (a.value(QStringLiteral("TargetMode")) == QLatin1String("External")) return bad(QStringLiteral("Slide liên kết bên ngoài."));
        const QString id = a.value(QStringLiteral("Id")).toString();
        const QString raw = a.value(QStringLiteral("Target")).toString();
        const QString path = QDir::cleanPath(raw.startsWith(QLatin1Char('/')) ? raw.mid(1) : QStringLiteral("ppt/") + raw);
        if (id.isEmpty() || targets.contains(id) || !path.startsWith(QLatin1String("ppt/slides/")) ||
            !path.endsWith(QLatin1String(".xml")) || path.contains(QLatin1Char('\\')) || !names.contains(path))
            return bad(QStringLiteral("Quan hệ slide không hợp lệ."));
        targets.insert(id, path);
    }
    if (rr.hasError()) return bad(rr.errorString());
    QXmlStreamReader sr(presentation); QStringList order; int depth = 0, listDepth = -1;
    bool root = false;
    while (!sr.atEnd()) {
        sr.readNext();
        if (sr.isDTD()) return bad(QStringLiteral("Không hỗ trợ XML có DTD."));
        if (sr.isStartElement()) {
            ++depth;
            if (depth == 1) {
                root = sr.namespaceUri() == P && sr.name() == QLatin1String("presentation");
                if (!root) return bad(QStringLiteral("Không phải PresentationML chuẩn transitional."));
            }
            if (depth == 2 && sr.namespaceUri() == P && sr.name() == QLatin1String("sldIdLst")) listDepth = depth;
            if (listDepth > 0 && depth == listDepth + 1 && sr.namespaceUri() == P && sr.name() == QLatin1String("sldId")) {
                const auto id = sr.attributes().value(R, QStringLiteral("id")).toString();
                if (!targets.contains(id) || order.contains(targets.value(id))) return bad(QStringLiteral("Không xác minh được thứ tự slide."));
                order << targets.value(id);
            }
        } else if (sr.isEndElement()) { if (depth == listDepth) listDepth = -1; --depth; }
    }
    if (sr.hasError() || !root || order.isEmpty()) return bad(QStringLiteral("Không đọc được danh sách slide."));
    return order;
}
// Append a direct XML child without rewriting unrelated bytes. The fragment
// declares its own namespace so the existing document's prefix is irrelevant.
static bool appendPackageChild(QByteArray* xml,const QString& ns,const QString& root,const QString& fragment){
    QString text=QString::fromUtf8(*xml);
    if(text.toUtf8()!=*xml)return false;
    QXmlStreamReader r(text);int depth=0;qsizetype offset=-1;bool valid=false;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return false;
        if(r.isStartElement()){if(++depth==1){valid=r.namespaceUri()==ns&&r.name()==root;if(!valid)return false;}}
        else if(r.isEndElement()){
            if(depth==1){const auto end=r.characterOffset();offset=text.lastIndexOf(QLatin1Char('<'),end-1);
                if(offset<0||text.mid(offset,2)!=QLatin1String("</"))return false;}
            --depth;
        }
    }
    if(r.hasError()||!valid||offset<0)return false;
    text.insert(offset,fragment);*xml=text.toUtf8();
    QXmlStreamReader verify(*xml);while(!verify.atEnd())verify.readNext();return !verify.hasError();
}
Result createDuplicateSlideCopy(const QString& source,const QString& destination,int slide1,const QByteArray& expectedSource){
    const auto fingerprint=expectedSource.isEmpty()?sourceFingerprint(source):expectedSource;
    if(!unchanged(source,fingerprint))return staleSource();
    QString error;const auto slides=slideEntries(source,&error);
    if(slide1<1||slide1>slides.size()||slides.size()>=10000)return fail(QStringLiteral("Slide không hợp lệ."));
    if(QFileInfo::exists(destination)||QFileInfo(destination).isSymLink())return fail(QStringLiteral("Tệp đích đã tồn tại."));
    ft::ZipReader zip;
    QByteArray slide,presentation,rels,types,slideRels;
    const QString original=slides[slide1-1],presentationPart=QStringLiteral("ppt/presentation.xml"),
        relationshipPart=QStringLiteral("ppt/_rels/presentation.xml.rels"),typesPart=QStringLiteral("[Content_Types].xml");
    const QFileInfo info(original);const auto relPart=info.path()+QStringLiteral("/_rels/")+info.fileName()+QStringLiteral(".rels");
    if(info.path()!=QLatin1String("ppt/slides")||!zip.open(source,&error)||
       !read(zip,original,&slide,&error)||!read(zip,presentationPart,&presentation,&error)||
       !read(zip,relationshipPart,&rels,&error)||!read(zip,typesPart,&types,&error)||!read(zip,relPart,&slideRels,&error))return fail(error);
    // Only clone shareable layout/image/hyperlink dependencies. Speaker notes
    // belong to one slide; leave them on the original. Reject charts, OLE,
    // comments, audio/video and other parts requiring independent cloning.
    QByteArray clonedRels;
    QXmlStreamReader sr(slideRels);QXmlStreamWriter sw(&clonedRels);
    sw.writeStartDocument();sw.writeStartElement("Relationships");sw.writeDefaultNamespace(PR);
    int depth=0;QSet<QString> used;int layouts=0;
    while(!sr.atEnd()){
        sr.readNext();if(sr.isDTD())return fail(QStringLiteral("Không hỗ trợ DTD."));
        if(sr.isStartElement()){
            ++depth;
            if(depth==1){if(sr.namespaceUri()!=PR||sr.name()!=QLatin1String("Relationships"))return fail(QStringLiteral("Quan hệ slide lỗi."));continue;}
            if(depth!=2||sr.namespaceUri()!=PR||sr.name()!=QLatin1String("Relationship"))return fail(QStringLiteral("Quan hệ slide chưa hỗ trợ."));
            const auto a=sr.attributes();const auto id=a.value("Id").toString(),type=a.value("Type").toString(),target=a.value("Target").toString();
            if(id.isEmpty()||target.isEmpty()||used.contains(id))return fail(QStringLiteral("ID quan hệ lỗi."));
            used.insert(id);
            if(type==R+QStringLiteral("/notesSlide"))continue;
            if(type==R+QStringLiteral("/slideLayout"))++layouts;
            else if(type==QLatin1String("http://schemas.microsoft.com/office/2007/relationships/hdphoto")){
                // Office picture corrections retain a shared JPEG XR source
                // alongside their PNG fallback. It is immutable, like an image,
                // and must travel with the cloned picture relationship.
                const auto mode=a.value("TargetMode").toString();
                const auto media=QDir::cleanPath(target.startsWith('/')?target.mid(1):info.path()+"/"+target);
                if((!mode.isEmpty()&&mode!="Internal")||target.contains('%')||target.contains(':')||
                   target.contains('#')||target.contains('?')||target.contains(QLatin1Char('\\'))||
                   !media.startsWith("ppt/media/")||QFileInfo(media).suffix().compare("wdp",Qt::CaseInsensitive)!=0||!zip.find(media))
                    return fail(QStringLiteral("Quan hệ ảnh HD Photo không hợp lệ."));
            }else if(type!=R+QStringLiteral("/image")&&type!=R+QStringLiteral("/hyperlink"))
                return fail(QStringLiteral("Slide có biểu đồ, media, bình luận hoặc đối tượng liên kết chưa hỗ trợ nhân bản an toàn."));
            sw.writeEmptyElement("Relationship");
            for(const auto& attr:a){
                if(!attr.namespaceUri().isEmpty())return fail(QStringLiteral("Quan hệ mở rộng chưa hỗ trợ."));
                sw.writeAttribute(attr.name().toString(),attr.value().toString());
            }
        }else if(sr.isEndElement())--depth;
    }
    if(sr.hasError()||layouts!=1)return fail(QStringLiteral("Không xác định được bố cục slide."));
    sw.writeEndElement();sw.writeEndDocument();
    QString newEntry,newRelEntry,newFile;
    for(int n=1;n<=10000;++n){
        newFile=QStringLiteral("slideDungCopy%1.xml").arg(n);
        newEntry=QStringLiteral("ppt/slides/")+newFile;
        newRelEntry=QStringLiteral("ppt/slides/_rels/")+newFile+QStringLiteral(".rels");
        if(!zip.find(newEntry)&&!zip.find(newRelEntry))break;
        newEntry.clear();
    }
    if(newEntry.isEmpty())return fail(QStringLiteral("Không tạo được tên slide mới."));
    QSet<QString> relationshipIds;QXmlStreamReader rr(rels);
    while(!rr.atEnd()){
        rr.readNext();if(rr.isDTD())return fail(QStringLiteral("Không hỗ trợ DTD."));
        if(rr.isStartElement()&&rr.namespaceUri()==PR&&rr.name()==QLatin1String("Relationship")){
            const auto id=rr.attributes().value("Id").toString();
            if(id.isEmpty()||relationshipIds.contains(id))return fail(QStringLiteral("ID quan hệ trùng."));
            relationshipIds.insert(id);
        }
    }
    if(rr.hasError())return fail(QStringLiteral("Quan hệ presentation lỗi."));
    QString rid;for(int i=1;i<=100000;++i){const auto candidate=QStringLiteral("rIdDungCopy%1").arg(i);if(!relationshipIds.contains(candidate)){rid=candidate;break;}}
    if(rid.isEmpty())return fail(QStringLiteral("Không tạo được ID quan hệ."));
    QString pt=QString::fromUtf8(presentation);if(pt.toUtf8()!=presentation)return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
    QXmlStreamReader pr(pt);depth=0;int listDepth=0,position=0;quint32 maxId=255;qsizetype insert=-1;QSet<quint32> slideIds;
    while(!pr.atEnd()){
        pr.readNext();if(pr.isDTD())return fail(QStringLiteral("Không hỗ trợ DTD."));
        if(pr.isStartElement()){
            ++depth;
            if(pr.name()==QLatin1String("sectionLst")||pr.name()==QLatin1String("custShowLst"))
                return fail(QStringLiteral("Chưa hỗ trợ nhân bản an toàn trong bài có section hoặc custom show."));
            if(depth==2&&pr.namespaceUri()==P&&pr.name()==QLatin1String("sldIdLst"))listDepth=depth;
            if(listDepth&&depth==listDepth+1&&pr.namespaceUri()==P&&pr.name()==QLatin1String("sldId")){
                bool ok=false;const auto id=pr.attributes().value("id").toUInt(&ok);
                if(!ok||id<256||id>=2147483647U||slideIds.contains(id))return fail(QStringLiteral("ID slide lỗi."));
                slideIds.insert(id);maxId=qMax(maxId,id);++position;
            }
        }else if(pr.isEndElement()){
            if(listDepth&&depth==listDepth+1&&pr.namespaceUri()==P&&pr.name()==QLatin1String("sldId")&&position==slide1)insert=pr.characterOffset();
            if(depth==listDepth)listDepth=0;--depth;
        }
    }
    if(pr.hasError()||position!=slides.size()||insert<0||maxId>=2147483646U)return fail(QStringLiteral("Không xác minh được danh sách slide."));
    pt.insert(insert,QStringLiteral("<p:sldId xmlns:p=\"%1\" xmlns:r=\"%2\" id=\"%3\" r:id=\"%4\"/>").arg(P,R,QString::number(maxId+1),rid));
    presentation=pt.toUtf8();
    if(!appendPackageChild(&rels,PR,QStringLiteral("Relationships"),QStringLiteral("<Relationship xmlns=\"%1\" Id=\"%2\" Type=\"%3/slide\" Target=\"slides/%4\"/>").arg(PR,rid,R,newFile))||
       !appendPackageChild(&types,QStringLiteral("http://schemas.openxmlformats.org/package/2006/content-types"),QStringLiteral("Types"),
           QStringLiteral("<Override xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\" PartName=\"/%1\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.slide+xml\"/>").arg(newEntry)))
        return fail(QStringLiteral("Không mở rộng được gói PPTX."));
    QTemporaryDir temp(QFileInfo(destination).absolutePath()+QStringLiteral("/.DungOffice-clone-XXXXXX"));
    if(!temp.isValid())return fail(QStringLiteral("Không tạo được thư mục tạm."));
    const auto output=temp.filePath("clone.pptx");
    const QHash<QString,QByteArray> changes{{presentationPart,presentation},{relationshipPart,rels},{typesPart,types}};
    const QHash<QString,QByteArray> additions{{newEntry,slide},{newRelEntry,clonedRels}};
    if(!dung::word::extendZipEntries(source,output,changes,additions,&error))return fail(error);
    auto expected=slides;expected.insert(slide1,newEntry);
    ft::ZipReader verify;
    if(slideEntries(output,&error)!=expected||!verify.open(output,&error)||verify.entries().size()!=zip.entries().size()+2)
        return fail(QStringLiteral("Không xác minh được thứ tự slide sau nhân bản."));
    for(const auto& item:zip.entries()){
        const auto* now=verify.find(item.name);
        if(!now)return fail(QStringLiteral("Mất mục gốc."));
        if(changes.contains(item.name)){QByteArray bytes;if(!verify.read(*now,&bytes,&error,32LL*1024*1024)||bytes!=changes.value(item.name))return fail(QStringLiteral("Mục danh sách slide không khớp."));}
        else if(now->crc!=item.crc||now->usize!=item.usize||now->csize!=item.csize||now->method!=item.method)return fail(QStringLiteral("Mục gốc bị thay đổi."));
    }
    for(auto it=additions.cbegin();it!=additions.cend();++it){
        QByteArray bytes;if(!read(verify,it.key(),&bytes,&error)||bytes!=it.value())return fail(QStringLiteral("Slide mới không khớp."));
    }
    if(!unchanged(source,fingerprint))return staleSource();
    if(!QFile::rename(output,destination))return fail(QStringLiteral("Không đặt được tên tệp đích."));
    return {true,{}};
}
// Only a transition-only Morph wrapper may be replaced. Reject other
// compatibility branches, unknown attributes and sound/timing children.
static bool editableMorphWrapper(const QString& text,QString* choiceAttrs,QString* fallbackAttrs){
    QXmlStreamReader r(text);
    const QString p14=QStringLiteral("http://schemas.microsoft.com/office/powerpoint/2010/main");
    const QString p159=QStringLiteral("http://schemas.microsoft.com/office/powerpoint/2015/09/main");
    int depth=0,branch=0,choices=0,fallbacks=0,transitions=0,effects=0;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return false;
        if(r.isStartElement()){
            ++depth;
            const auto ns=r.namespaceUri(),name=r.name();
            const auto attrs=r.attributes();
            if(depth==1){
                if(name!=QLatin1String("scope"))return false;
            }else if(depth==2){
                if(ns!=MC||name!=QLatin1String("AlternateContent")||!attrs.isEmpty())return false;
            }else if(depth==3){
                if(ns!=MC)return false;
                if(name==QLatin1String("Choice")&&!choices&&!fallbacks){
                    ++choices;branch=1;
                    if(attrs.size()!=1||attrs.value(QLatin1String("Requires")).isEmpty())return false;
                }else if(name==QLatin1String("Fallback")&&choices==1&&!fallbacks){
                    ++fallbacks;branch=2;if(!attrs.isEmpty())return false;
                }else return false;
                transitions=0;effects=0;
            }else if(depth==4){
                if(ns!=P||name!=QLatin1String("transition")||++transitions!=1)return false;
                for(const auto& a:attrs){
                    if(a.namespaceUri()==p14&&a.name()==QLatin1String("dur")){
                        if(branch==2&&fallbackAttrs)*fallbackAttrs+=QStringLiteral(" p14:dur=\"%1\"").arg(a.value().toString().toHtmlEscaped());
                        continue;
                    }
                    if(!a.namespaceUri().isEmpty()||(a.name()!=QLatin1String("spd")&&
                       a.name()!=QLatin1String("advClick")&&a.name()!=QLatin1String("advTm")))return false;
                    auto* target=branch==1?choiceAttrs:fallbackAttrs;
                    if(target)*target+=QStringLiteral(" %1=\"%2\"").arg(a.name().toString(),a.value().toString().toHtmlEscaped());
                }
            }else if(depth==5){
                if(++effects!=1)return false;
                if(branch==1){
                    if(ns!=p159||name!=QLatin1String("morph")||attrs.size()!=1||
                       attrs.value(QLatin1String("option"))!=QLatin1String("byObject"))return false;
                }else if(ns!=P||name!=QLatin1String("fade")||!attrs.isEmpty())return false;
            }else return false;
        }else if(r.isEndElement()){
            if(depth==3&&(transitions!=1||effects!=1))return false;
            --depth;
        }else if(r.isCharacters()&&!r.isWhitespace())return false;
    }
    return !r.hasError()&&choices==1&&fallbacks==1;
}
Result patchXml(const QByteArray& xml, const Options& o, QByteArray* output) {
    if (!output || o.speed < 0 || o.speed > 2 || o.autoAdvanceMs < 0 || o.autoAdvanceMs > 600000 || (!o.onClick && !o.autoAdvanceMs))
        return fail(QStringLiteral("Thông số Transition không hợp lệ."));
    // Giữ nguyên chuỗi UTF-8 gốc; không chấp nhận mã hóa khác để tránh thay đổi dữ liệu.
    const QString text = QString::fromUtf8(xml);
    if (text.toUtf8() != xml) return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
    QXmlStreamReader xr(text);
    int depth = 0;
    qsizetype insertion = -1, oldStart = -1, oldEnd = -1;
    bool root = false, common = false, inTransition = false, inMorphWrapper=false;
    int oldEffectCount=0;
    const QString durationNs=QStringLiteral("http://schemas.microsoft.com/office/powerpoint/2010/main");
    QString rootNamespaces,existingChoiceAttrs,existingFallbackAttrs;
    bool existingMorph=false;
    const bool wantsMorph=o.effect==Effect::Morph;
    if(wantsMorph&&(o.morphDurationMs<100||o.morphDurationMs>10000))
        return fail(QStringLiteral("Thời lượng Morph phải từ 100 đến 10000 ms."));
    auto tokenStart = [&]() -> qsizetype {
        const qsizetype off = xr.characterOffset();
        if (off <= 0 || off > text.size() || text.at(off - 1) != QLatin1Char('>')) return -1;
        const qsizetype start = text.lastIndexOf(QLatin1Char('<'), off - 1);
        return start;
    };
    while (!xr.atEnd()) {
        xr.readNext();
        if (xr.isDTD()) return fail(QStringLiteral("Không hỗ trợ XML có DTD."));
        if (xr.isStartElement()) {
            ++depth;
            if (depth == 1) {
                root = xr.namespaceUri() == P && xr.name() == QLatin1String("sld");
                if (!root) return fail(QStringLiteral("Không nhận diện được slide PresentationML."));
                for(const auto& decl:xr.namespaceDeclarations()){
                    auto uri=decl.namespaceUri().toString().toHtmlEscaped();
                    rootNamespaces+=decl.prefix().isEmpty()?QStringLiteral(" xmlns=\"%1\"").arg(uri):
                        QStringLiteral(" xmlns:%1=\"%2\"").arg(decl.prefix().toString(),uri);
                }
            } else if (depth == 2) {
                const auto ns = xr.namespaceUri().toString(), name = xr.name().toString();
                if (ns == MC && name == QLatin1String("AlternateContent")){
                    if(!wantsMorph||oldStart>=0)return fail(QStringLiteral("Slide có cấu trúc tương thích mở rộng; chưa hỗ trợ thay Transition."));
                    oldStart=tokenStart();if(oldStart<0)return fail(QStringLiteral("Không xác minh được vị trí Morph."));
                    inMorphWrapper=true;continue;
                }
                if (ns != P) return fail(QStringLiteral("Phần tử slide mở rộng chưa được hỗ trợ."));
                if (name == QLatin1String("cSld")) common = true;
                if (name == QLatin1String("transition")) {
                    if (oldStart >= 0) return fail(QStringLiteral("Có nhiều transition."));
                    oldStart = tokenStart(); if (oldStart < 0) return fail(QStringLiteral("Không xác minh được vị trí transition."));
                    inTransition = true;
                    for (const auto& a : xr.attributes()){
                        // Explicitly changing the effect/speed may replace the
                        // old known PowerPoint duration; unknown extensions stay protected.
                        if(a.namespaceUri()==durationNs&&a.name()==QLatin1String("dur")){
                            bool ok=false;const int ms=a.value().toInt(&ok);
                            if(ok&&ms>=0&&ms<=10000)continue;
                        }
                        if (!a.namespaceUri().isEmpty() || (a.name() != QLatin1String("spd") && a.name() != QLatin1String("advClick") && a.name() != QLatin1String("advTm")))
                            return fail(QStringLiteral("Transition mở rộng có thuộc tính chưa hỗ trợ; giữ nguyên."));
                    }
                } else if ((name == QLatin1String("timing") || name == QLatin1String("extLst")) && insertion < 0) {
                    insertion = tokenStart();
                    if (insertion < 0) return fail(QStringLiteral("Không xác minh được vị trí trước timing/extLst."));
                }
            } else if (inTransition) {
                const auto n = xr.name().toString();
                static const QSet<QString> editableEffects{
                    "fade","push","wipe","dissolve","cover","pull","split","blinds","checker","circle","diamond","wheel","cut"
                };
                if (depth != 3 || xr.namespaceUri() != P || !editableEffects.contains(n)||++oldEffectCount>1)
                    return fail(QStringLiteral("Transition cũ có âm thanh hoặc thành phần chưa hỗ trợ; giữ nguyên."));
                for(const auto& a:xr.attributes()){
                    const auto key=a.name();
                    const bool known=(key==QLatin1String("dir")&&(n=="push"||n=="wipe"||n=="cover"||n=="pull"||n=="split"||n=="blinds"||n=="checker"))||
                        (key==QLatin1String("orient")&&n=="split")||(key==QLatin1String("spokes")&&n=="wheel")||
                        (key==QLatin1String("thruBlk")&&(n=="fade"||n=="cut"));
                    if(!a.namespaceUri().isEmpty()||!known)return fail(QStringLiteral("Thuộc tính hiệu ứng chưa hỗ trợ; giữ nguyên."));
                }
            }
        } else if (xr.isEndElement()) {
            if(depth==2&&inMorphWrapper){
                oldEnd=xr.characterOffset();inMorphWrapper=false;
                // Parse the exact original wrapper with inherited namespace
                // declarations supplied by the slide root.
                const auto wrapper=text.mid(oldStart,oldEnd-oldStart);
                if(!editableMorphWrapper(QStringLiteral("<scope")+rootNamespaces+QStringLiteral(">")+wrapper+QStringLiteral("</scope>"),&existingChoiceAttrs,&existingFallbackAttrs))
                    return fail(QStringLiteral("Morph gốc có thành phần chưa hỗ trợ; giữ nguyên."));
                existingMorph=true;
            }
            if (depth == 2 && inTransition) { oldEnd = xr.characterOffset(); inTransition = false; }
            if (depth == 1 && insertion < 0) insertion = tokenStart();
            --depth;
        }
    }
    if (xr.hasError() || !root || !common || insertion < 0 || (oldStart >= 0 && (oldEnd <= oldStart || oldEnd > text.size())))
        return fail(QStringLiteral("XML slide lỗi hoặc không tìm được vị trí hợp lệ."));
    if(oldStart>=0&&!existingMorph){
        const auto original=dung::pptmodel::readNativeTransition(xml);
        if(!original.present||!original.supported)return fail(QStringLiteral("Thông số Transition gốc chưa hỗ trợ; giữ nguyên."));
    }
    QString fragment;
    if(wantsMorph){
        const QString click=o.onClick?QStringLiteral("1"):QStringLiteral("0");
        const QString advance=o.autoAdvanceMs?QStringLiteral(" advTm=\"%1\"").arg(o.autoAdvanceMs):QString();
        const QString commonAttrs=QStringLiteral(" spd=\"slow\" advClick=\"%1\"%2").arg(click,advance);
        const bool preserve=existingMorph&&o.preserveMorphAdvance;
        const QString choiceAttrs=preserve?existingChoiceAttrs:commonAttrs;
        const QString fallbackAttrs=preserve?existingFallbackAttrs:commonAttrs;
        fragment=QStringLiteral("<mc:AlternateContent xmlns:mc=\"%1\" xmlns:p=\"%2\" xmlns:p14=\"http://schemas.microsoft.com/office/powerpoint/2010/main\" xmlns:p159=\"http://schemas.microsoft.com/office/powerpoint/2015/09/main\"><mc:Choice Requires=\"p159\"><p:transition%3 p14:dur=\"%4\"><p159:morph option=\"byObject\"/></p:transition></mc:Choice><mc:Fallback><p:transition%5><p:fade/></p:transition></mc:Fallback></mc:AlternateContent>").arg(MC,P,choiceAttrs,QString::number(o.morphDurationMs),fallbackAttrs);
    }else if (o.effect != Effect::None || o.autoAdvanceMs > 0 || !o.onClick) {
        const QString speeds[] = {QStringLiteral("slow"), QStringLiteral("med"), QStringLiteral("fast")};
        fragment = QStringLiteral("<p:transition xmlns:p=\"%1\" spd=\"%2\" advClick=\"%3\"").arg(P, speeds[o.speed], o.onClick ? QStringLiteral("1") : QStringLiteral("0"));
        if (o.autoAdvanceMs) fragment += QStringLiteral(" advTm=\"%1\"").arg(o.autoAdvanceMs);
        fragment += QLatin1Char('>');
        switch (o.effect) {
        case Effect::None: break;
        case Effect::Fade: fragment += QStringLiteral("<p:fade/>"); break;
        case Effect::PushLeft: fragment += QStringLiteral("<p:push dir=\"l\"/>"); break;
        case Effect::WipeLeft: fragment += QStringLiteral("<p:wipe dir=\"l\"/>"); break;
        case Effect::Dissolve: fragment += QStringLiteral("<p:dissolve/>"); break;
        case Effect::PushRight: fragment += QStringLiteral("<p:push dir=\"r\"/>"); break;
        case Effect::PushUp: fragment += QStringLiteral("<p:push dir=\"u\"/>"); break;
        case Effect::PushDown: fragment += QStringLiteral("<p:push dir=\"d\"/>"); break;
        case Effect::WipeRight: fragment += QStringLiteral("<p:wipe dir=\"r\"/>"); break;
        case Effect::WipeUp: fragment += QStringLiteral("<p:wipe dir=\"u\"/>"); break;
        case Effect::WipeDown: fragment += QStringLiteral("<p:wipe dir=\"d\"/>"); break;
        case Effect::CoverLeft: fragment += QStringLiteral("<p:cover dir=\"l\"/>"); break;
        case Effect::CoverRight: fragment += QStringLiteral("<p:cover dir=\"r\"/>"); break;
        case Effect::CoverUp: fragment += QStringLiteral("<p:cover dir=\"u\"/>"); break;
        case Effect::CoverDown: fragment += QStringLiteral("<p:cover dir=\"d\"/>"); break;
        case Effect::PullLeft: fragment += QStringLiteral("<p:pull dir=\"l\"/>"); break;
        case Effect::PullRight: fragment += QStringLiteral("<p:pull dir=\"r\"/>"); break;
        case Effect::PullUp: fragment += QStringLiteral("<p:pull dir=\"u\"/>"); break;
        case Effect::PullDown: fragment += QStringLiteral("<p:pull dir=\"d\"/>"); break;
        case Effect::CoverLeftUp: fragment += QStringLiteral("<p:cover dir=\"lu\"/>"); break;
        case Effect::CoverRightUp: fragment += QStringLiteral("<p:cover dir=\"ru\"/>"); break;
        case Effect::CoverLeftDown: fragment += QStringLiteral("<p:cover dir=\"ld\"/>"); break;
        case Effect::CoverRightDown: fragment += QStringLiteral("<p:cover dir=\"rd\"/>"); break;
        case Effect::PullLeftUp: fragment += QStringLiteral("<p:pull dir=\"lu\"/>"); break;
        case Effect::PullRightUp: fragment += QStringLiteral("<p:pull dir=\"ru\"/>"); break;
        case Effect::PullLeftDown: fragment += QStringLiteral("<p:pull dir=\"ld\"/>"); break;
        case Effect::PullRightDown: fragment += QStringLiteral("<p:pull dir=\"rd\"/>"); break;
        case Effect::SplitHorizontalOut: fragment += QStringLiteral("<p:split orient=\"horz\" dir=\"out\"/>"); break;
        case Effect::SplitHorizontalIn: fragment += QStringLiteral("<p:split orient=\"horz\" dir=\"in\"/>"); break;
        case Effect::SplitVerticalOut: fragment += QStringLiteral("<p:split orient=\"vert\" dir=\"out\"/>"); break;
        case Effect::SplitVerticalIn: fragment += QStringLiteral("<p:split orient=\"vert\" dir=\"in\"/>"); break;
        case Effect::BlindsHorizontal: fragment += QStringLiteral("<p:blinds dir=\"horz\"/>"); break;
        case Effect::BlindsVertical: fragment += QStringLiteral("<p:blinds dir=\"vert\"/>"); break;
        case Effect::CheckerHorizontal: fragment += QStringLiteral("<p:checker dir=\"horz\"/>"); break;
        case Effect::CheckerVertical: fragment += QStringLiteral("<p:checker dir=\"vert\"/>"); break;
        case Effect::Circle: fragment += QStringLiteral("<p:circle/>"); break;
        case Effect::Diamond: fragment += QStringLiteral("<p:diamond/>"); break;
        case Effect::Wheel1: fragment += QStringLiteral("<p:wheel spokes=\"1\"/>"); break;
        case Effect::Wheel2: fragment += QStringLiteral("<p:wheel spokes=\"2\"/>"); break;
        case Effect::Wheel3: fragment += QStringLiteral("<p:wheel spokes=\"3\"/>"); break;
        case Effect::Wheel4: fragment += QStringLiteral("<p:wheel spokes=\"4\"/>"); break;
        case Effect::Wheel8: fragment += QStringLiteral("<p:wheel spokes=\"8\"/>"); break;
        default: return fail(QStringLiteral("Hiệu ứng không hợp lệ."));
        }
        fragment += QStringLiteral("</p:transition>");
    }
    QString patched = text;
    if (oldStart >= 0) patched.replace(oldStart, oldEnd - oldStart, fragment);
    else patched.insert(insertion, fragment);
    // Reparse and verify direct transition count, without rewriting other bytes.
    QXmlStreamReader verify(patched); depth = 0; int count = 0;
    while (!verify.atEnd()) {
        verify.readNext();
        if (verify.isStartElement()) { ++depth; if (depth == 2 && verify.namespaceUri() == P && verify.name() == QLatin1String("transition")) ++count; }
        else if (verify.isEndElement()) --depth;
    }
    if (verify.hasError() || count != (fragment.isEmpty()||wantsMorph ? 0 : 1)||
        (wantsMorph&&slideshow::nativeSlideTiming(patched.toUtf8()).morphMs!=o.morphDurationMs))
        return fail(QStringLiteral("XML sau chỉnh không qua kiểm tra."));
    *output = patched.toUtf8(); return {true, {}};
}
namespace {
struct AnimScan { QString error; QList<Shape> shapes; qsizetype insertion = -1; bool hasTiming = false, emptyTiming=false; qsizetype timingStart=-1,timingEnd=-1; };
AnimScan scanAnimation(const QString& text) {
    AnimScan out;
    QXmlStreamReader xr(text);
    QStringList path;
    QSet<unsigned> ids;
    bool root = false, common = false;
    bool transitionSeen = false, alternate = false, fallbackSeen = false;
    int choices = 0, branchTransitions = 0;
    auto tokenStart = [&]() -> qsizetype {
        const qsizetype off = xr.characterOffset();
        if (off <= 0 || off > text.size() || text.at(off-1) != QLatin1Char('>')) return -1;
        return text.lastIndexOf(QLatin1Char('<'), off-1);
    };
    auto bad = [&](const QString& why) { out.error = why; return out; };
    while (!xr.atEnd()) {
        xr.readNext();
        if (xr.isDTD()) return bad(QStringLiteral("Không hỗ trợ XML có DTD."));
        if (xr.isStartElement()) {
            const bool isP = xr.namespaceUri() == P;
            const QString n = isP ? xr.name().toString() : QStringLiteral("!");
            path << n;
            if (path.size() == 1) {
                root = n == QLatin1String("sld");
                if (!root) return bad(QStringLiteral("Không phải slide PresentationML."));
            } else if (path.size() == 2) {
                if (!isP) {
                    // Preserve transition-only compatibility alternatives verbatim.
                    // Never allow hidden timing to be overwritten.
                    if (xr.namespaceUri() != MC || xr.name() != QLatin1String("AlternateContent") ||
                        !common || transitionSeen || out.hasTiming || out.insertion >= 0)
                        return bad(QStringLiteral("Slide có cấu trúc mở rộng chưa hỗ trợ: %1.").arg(xr.qualifiedName().toString()));
                    alternate = true; transitionSeen = true; choices = 0; fallbackSeen = false;
                }
                if (n == QLatin1String("cSld")) common = true;
                if (n == QLatin1String("transition")) {
                    if (transitionSeen || out.hasTiming || out.insertion >= 0)
                        return bad(QStringLiteral("Thứ tự Transition không hợp lệ."));
                    transitionSeen = true;
                }
                if(n==QLatin1String("timing")){
                    if(out.hasTiming)return bad(QStringLiteral("Slide chứa nhiều phần timing."));
                    out.hasTiming=true;out.emptyTiming=xr.attributes().isEmpty();out.timingStart=tokenStart();
                    if(out.timingStart<0)return bad(QStringLiteral("Không xác minh được đầu timing."));
                }
                if (n == QLatin1String("extLst") && out.insertion < 0) {
                    out.insertion = tokenStart();
                    if (out.insertion < 0) return bad(QStringLiteral("Không xác minh vị trí timing."));
                }
            }
            // Also accept empty tnLst/bldLst emitted by the engine, but never unknown descendants.
            if(path.size()>2&&path.at(1)==QLatin1String("timing")&&
               (path.size()!=3||(n!=QLatin1String("tnLst")&&n!=QLatin1String("bldLst"))||!xr.attributes().isEmpty()))out.emptyTiming=false;
            if (alternate && path.size() >= 3) {
                if (path.size() == 3) {
                    if (xr.namespaceUri() != MC)
                        return bad(QStringLiteral("Nhánh tương thích Transition không hợp lệ."));
                    if (xr.name() == QLatin1String("Choice") && !fallbackSeen &&
                        !xr.attributes().value(QStringLiteral("Requires")).toString().trimmed().isEmpty()) {
                        ++choices;
                    } else if (xr.name() == QLatin1String("Fallback") && choices > 0 && !fallbackSeen) {
                        fallbackSeen = true;
                    } else return bad(QStringLiteral("Nhánh tương thích Transition không hợp lệ."));
                    branchTransitions = 0;
                } else if (path.size() == 4) {
                    if (n != QLatin1String("transition") || ++branchTransitions != 1)
                        return bad(QStringLiteral("Nhánh tương thích không chỉ chứa Transition; giữ nguyên slide."));
                } else if (n == QLatin1String("timing") || n == QLatin1String("cNvPr") ||
                           n == QLatin1String("cSld") || n == QLatin1String("spTree")) {
                    return bad(QStringLiteral("Nhánh tương thích chứa nội dung hoặc timing chưa hỗ trợ."));
                }
            }
            if (n == QLatin1String("cNvPr")) {
                bool ok = false;
                const unsigned id = xr.attributes().value(QStringLiteral("id")).toUInt(&ok);
                if (!ok || !id || ids.contains(id)) return bad(QStringLiteral("ID đối tượng thiếu hoặc trùng."));
                ids.insert(id);
                if (path.size() == 6 && path[0] == QLatin1String("sld") && path[1] == QLatin1String("cSld") &&
                    path[2] == QLatin1String("spTree") &&
                    ((path[3] == QLatin1String("sp") && path[4] == QLatin1String("nvSpPr")) ||
                     (path[3] == QLatin1String("pic") && path[4] == QLatin1String("nvPicPr")) ||
                     (path[3] == QLatin1String("graphicFrame") && path[4] == QLatin1String("nvGraphicFramePr")) ||
                     (path[3] == QLatin1String("grpSp") && path[4] == QLatin1String("nvGrpSpPr")))) {
                    // A top-level group is one animation target. Its descendants
                    // remain excluded to prevent parent/child timing conflicts.
                    QString label = xr.attributes().value(QStringLiteral("name")).toString();
                    if (path[3] == QLatin1String("grpSp"))
                        label = QStringLiteral("[Nhóm] ") + label;
                    out.shapes.append({id, label});
                }
            }
        } else if (xr.isCharacters()&&!xr.isWhitespace()&&path.size()>=2&&path.at(1)==QLatin1String("timing")){
            out.emptyTiming=false;
        } else if ((xr.isComment()||xr.isProcessingInstruction())&&path.size()>=2&&path.at(1)==QLatin1String("timing")){
            out.emptyTiming=false;
        } else if (xr.isEndElement()) {
            if (alternate && path.size() == 3 && branchTransitions != 1 && !(fallbackSeen&&branchTransitions==0))
                return bad(QStringLiteral("Nhánh tương thích thiếu Transition."));
            if (alternate && path.size() == 2) {
                if (choices == 0)
                    return bad(QStringLiteral("Transition tương thích thiếu Choice."));
                alternate = false;
            }
            if(path.size()==2&&path.last()==QLatin1String("timing")){
                out.timingEnd=xr.characterOffset();
                if(out.timingEnd<=out.timingStart||out.timingEnd>text.size()||text.at(out.timingEnd-1)!=QLatin1Char('>'))
                    return bad(QStringLiteral("Không xác minh được cuối timing."));
            }
            if (path.size() == 1 && out.insertion < 0) out.insertion = tokenStart();
            if (!path.isEmpty()) path.removeLast();
        }
    }
    if (xr.hasError() || !root || !common || out.insertion < 0) return bad(QStringLiteral("XML slide không hợp lệ."));
    return out;
}
}
QList<Shape> slideShapes(const QString& source, int slide1, QString* error, bool allowExisting, bool* hasTiming) {
    if (hasTiming) *hasTiming=false;
    if (error) error->clear();
    QString e;
    const auto order = slideEntries(source, &e);
    if (slide1 < 1 || slide1 > order.size()) { if (error) *error = e.isEmpty() ? QStringLiteral("Slide không tồn tại.") : e; return {}; }
    ft::ZipReader z; QByteArray xml;
    if (!z.open(source, &e) || !read(z, order.at(slide1-1), &xml, &e)) { if (error) *error = e; return {}; }
    const QString text = QString::fromUtf8(xml);
    if (text.toUtf8() != xml) { if (error) *error = QStringLiteral("Chỉ hỗ trợ XML UTF-8."); return {}; }
    const auto scan = scanAnimation(text);
    if (!scan.error.isEmpty() || (scan.hasTiming && !scan.emptyTiming && !allowExisting)) {
        if (error) *error = scan.error.isEmpty() ? QStringLiteral("Slide đã có Animation. Mở bảng Animation và chọn Thay danh sách nếu muốn tạo lại.") : scan.error;
        return {};
    }
    if (hasTiming) *hasTiming=scan.hasTiming&&!scan.emptyTiming;
    if (scan.shapes.isEmpty() && error) *error = QStringLiteral("Không có hộp chữ, hình, ảnh, bảng, biểu đồ hoặc nhóm đối tượng cấp ngoài có thể tạo hiệu ứng.");
    return scan.shapes;
}
Result planAnimation(const QList<AnimationOptions>& effects,QList<AnimationTiming>* timing) {
    if(!timing || effects.isEmpty() || effects.size()>100)return fail(QStringLiteral("Chọn từ 1 đến 100 Animation."));
    const bool automatic=effects.first().trigger==AnimationTrigger::SlideStart;
    if(!automatic&&effects.first().trigger!=AnimationTrigger::Click)
        return fail(QStringLiteral("Dòng đầu phải bắt đầu khi nhấp chuột hoặc khi vào slide."));
    if(automatic&&effects.size()>32)return fail(QStringLiteral("Nhóm tự chạy tối đa 32 hiệu ứng."));
    QList<AnimationTiming> plan;QHash<unsigned,AnimationTiming> entrances;QSet<unsigned> exits;
    for(const auto& o:effects){
        if(!o.shapeId || o.durationMs<100 || o.durationMs>10000 || o.delayMs<0 || o.delayMs>30000 ||
           int(o.filter)<int(AnimationFilter::None)||int(o.filter)>int(AnimationFilter::TurnAndGrow)||
           (o.fade&&o.filter!=AnimationFilter::None))
            return fail(QStringLiteral("Thông số Animation không hợp lệ."));
        const bool motion=!o.motionPath.isEmpty(),emphasis=emphasisEffect(o);
        if(o.repeatCount<1||o.repeatCount>20)return fail(QStringLiteral("Số lần lặp phải từ 1 đến 20."));
        if(o.smoothStart<0||o.smoothEnd<0||o.smoothStart>100||o.smoothEnd>100||o.smoothStart+o.smoothEnd>100)
            return fail(QStringLiteral("Tổng Smooth Start và Smooth End không được vượt 100%."));
        if(!emphasis&&(o.autoReverse||!o.holdFinal||o.repeatCount!=1||o.smoothStart||o.smoothEnd))return fail(QStringLiteral("Lặp, đảo chiều và giữ trạng thái chỉ áp dụng cho Emphasis hoặc Motion Path."));
        if(emphasis&&(o.exit||o.fade||o.filter!=AnimationFilter::None||
           int(motion)+int(o.spinDegrees!=0)+int(o.scalePercent!=0)!=1||
           o.spinDegrees< -3600||o.spinDegrees>3600||o.scalePercent<0||o.scalePercent>1000))
            return fail(QStringLiteral("Thông số Emphasis không hợp lệ."));
        if(motion){
            QPainterPath path;
            // Canonical XML attribute content only; preserve exact tokens.
            if(o.exit||o.fade||o.filter!=AnimationFilter::None||
               !QRegularExpression(QStringLiteral("^[MLCZElcz0-9eE+., -]+$")).match(o.motionPath).hasMatch()||
               !dung::pptmodel::parseMotionPath(o.motionPath,&path)||path.pointAtPercent(0)!=QPointF())
                return fail(QStringLiteral("Motion Path phải bắt đầu tại tâm đối tượng, dùng đường thẳng hoặc Bézier hợp lệ."));
        }
        if(exits.contains(o.shapeId) || (!emphasis&&!o.exit && entrances.contains(o.shapeId)))
            return fail(QStringLiteral("Mỗi đối tượng tối đa một hiệu ứng vào rồi một hiệu ứng ra; không thêm sau hiệu ứng ra."));
        if(o.filter==AnimationFilter::TurnAndGrow&&!automatic)
            return fail(QStringLiteral("Xoay và phóng to cần nhóm tự chạy khi vào slide."));
        if(automatic&&(o.exit||(!o.fade&&o.filter!=AnimationFilter::Wipe&&o.filter!=AnimationFilter::TurnAndGrow)||
           o.trigger!=(plan.isEmpty()?AnimationTrigger::SlideStart:AnimationTrigger::WithPrevious)))
            return fail(QStringLiteral("Tự chạy khi vào slide: chỉ Fade, Wipe hoặc Xoay và phóng to vào; các dòng sau chọn Cùng hiệu ứng trước và đặt độ trễ."));
        AnimationTiming t;
        if(o.trigger==AnimationTrigger::SlideStart){
            if(!plan.isEmpty())return fail(QStringLiteral("Chỉ dòng đầu được bắt đầu khi vào slide."));
            t.click=1;t.startMs=o.delayMs;
        }else if(o.trigger==AnimationTrigger::Click){t.click=plan.isEmpty()?1:plan.last().click+1;t.startMs=o.delayMs;}
        else if(o.trigger==AnimationTrigger::WithPrevious){t.click=plan.last().click;t.startMs=plan.last().startMs+o.delayMs;}
        else if(o.trigger==AnimationTrigger::AfterPrevious){t.click=plan.last().click;t.startMs=plan.last().endMs+o.delayMs;}
        else return fail(QStringLiteral("Chế độ bắt đầu không hợp lệ."));
        if(automatic&&t.startMs>30000)return fail(QStringLiteral("Độ trễ tự chạy tối đa 30 giây tính từ đầu slide."));
        t.endMs=t.startMs+(timedEffect(o)?o.durationMs*(o.autoReverse?2:1)*o.repeatCount+(o.exit?1:0):1);
        if(t.endMs>600000)return fail(QStringLiteral("Mỗi nhóm nhấp chuột tối đa 600 giây."));
        if(o.exit){
            if(entrances.contains(o.shapeId)){
                const auto entry=entrances.value(o.shapeId);
                if(t.click<entry.click || (t.click==entry.click && t.startMs<entry.endMs))
                    return fail(QStringLiteral("Hiệu ứng ra phải bắt đầu sau khi hiệu ứng vào kết thúc."));
            }
            exits.insert(o.shapeId);
        }else if(!emphasis)entrances.insert(o.shapeId,t);
        plan.append(t);
    }
    *timing=plan;return {true,{}};
}

Result patchAnimationSequenceXml(const QByteArray& xml, const QList<AnimationOptions>& effects, QByteArray* output) {
    if(!output)return fail(QStringLiteral("Thiếu bộ đệm đầu ra."));
    QList<AnimationTiming> plan;
    const auto planned=planAnimation(effects,&plan);
    if(!planned.ok)return planned;
    QString text = QString::fromUtf8(xml);
    if (text.toUtf8() != xml) return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
    const auto scan = scanAnimation(text);
    if (!scan.error.isEmpty()) return fail(scan.error);
    if (scan.hasTiming){
        if(!scan.emptyTiming)return fail(QStringLiteral("Slide đã có timing; không ghi đè."));
        QByteArray bare;
        const auto cleared=clearAnimationXml(xml,&bare);
        if(!cleared.ok)return cleared;
        return patchAnimationSequenceXml(bare,effects,output);
    }
    QSet<unsigned> valid;
    for(const auto& shape:scan.shapes)valid.insert(shape.id);
    QString sequence,children;
    int nextId=3,clickId=0;
    const bool automatic=effects.first().trigger==AnimationTrigger::SlideStart;
    auto flush=[&]{
        if(children.isEmpty())return;
        const QString start=automatic?QStringLiteral("<p:cond evt=\"onBegin\" delay=\"0\"><p:tn val=\"2\"/></p:cond>"):QString();
        sequence+=QStringLiteral("<p:par><p:cTn id=\"%1\" fill=\"hold\"><p:stCondLst><p:cond delay=\"indefinite\"/>%3</p:stCondLst><p:childTnLst>%2</p:childTnLst></p:cTn></p:par>").arg(clickId).arg(children,start);
        children.clear();
    };
    for(int index=0;index<effects.size();++index) {
        const auto& o=effects[index];
        if(!valid.contains(o.shapeId))return fail(QStringLiteral("Đối tượng không còn trên slide."));
        if(o.trigger==AnimationTrigger::Click||o.trigger==AnimationTrigger::SlideStart){flush();clickId=nextId++;}
        const int groupId=nextId++,effectId=nextId++,visibilityId=nextId++;
        const QString target = QStringLiteral("<p:tgtEl><p:spTgt spid=\"%1\"/></p:tgtEl>").arg(o.shapeId);
        // Entrance becomes visible at its start; exit becomes hidden at its end.
        const int visibilityDelay = o.exit && timedEffect(o) ? o.durationMs : 0;
        const QString visibility = o.exit ? QStringLiteral("hidden") : QStringLiteral("visible");
        QString behavior = QStringLiteral("<p:set><p:cBhvr><p:cTn id=\"%1\" dur=\"1\" fill=\"hold\"><p:stCondLst><p:cond delay=\"%2\"/></p:stCondLst></p:cTn>%3<p:attrNameLst><p:attrName>style.visibility</p:attrName></p:attrNameLst></p:cBhvr><p:to><p:strVal val=\"%4\"/></p:to></p:set>").arg(visibilityId).arg(visibilityDelay).arg(target,visibility);
        int presetId=o.fade?10:1,presetSubtype=0;
        QString filter=o.fade?QStringLiteral("fade"):QString();
        // IDs and filters correspond to LibreOffice's PresentationML import
        // tables (commontimenodecontext.cxx and pptfilterhelpers.cxx).
        switch(o.filter){
        case AnimationFilter::None:break;
        case AnimationFilter::Wipe:presetId=22;filter=QStringLiteral("wipe(left)");break;
        case AnimationFilter::Blinds:presetId=3;filter=QStringLiteral("blinds(vertical)");break;
        case AnimationFilter::Circle:presetId=6;filter=QStringLiteral("circle(out)");break;
        case AnimationFilter::Diamond:presetId=8;filter=QStringLiteral("diamond(out)");break;
        case AnimationFilter::Dissolve:presetId=9;filter=QStringLiteral("dissolve");break;
        case AnimationFilter::Wheel:presetId=21;filter=QStringLiteral("wheel(4)");break;
        case AnimationFilter::Checkerboard:presetId=5;filter=QStringLiteral("checkerboard(across)");break;
        case AnimationFilter::Split:presetId=16;filter=QStringLiteral("barn(outVertical)");break;
        case AnimationFilter::FlyLeft:presetId=2;presetSubtype=8;break;
        case AnimationFilter::FlyRight:presetId=2;presetSubtype=2;break;
        case AnimationFilter::FlyTop:presetId=2;presetSubtype=1;break;
        case AnimationFilter::FlyBottom:presetId=2;presetSubtype=4;break;
        case AnimationFilter::Zoom:presetId=23;presetSubtype=o.exit?32:16;break;
        case AnimationFilter::TurnAndGrow:presetId=31;filter=QStringLiteral("fade");break;
        }
        // Numeric animation keyframes for native PPTX position and size.
        auto animate=[&](const QString& property,QString from,QString to){
            if(o.exit)qSwap(from,to);
            const int id=nextId++;
            return QStringLiteral("<p:anim calcmode=\"lin\" valueType=\"num\"><p:cBhvr><p:cTn id=\"%1\" dur=\"%2\" fill=\"hold\"/>%3<p:attrNameLst><p:attrName>%4</p:attrName></p:attrNameLst></p:cBhvr><p:tavLst><p:tav tm=\"0\"><p:val><p:strVal val=\"%5\"/></p:val></p:tav><p:tav tm=\"100000\"><p:val><p:strVal val=\"%6\"/></p:val></p:tav></p:tavLst></p:anim>")
                .arg(id).arg(o.durationMs).arg(target,property,from,to);
        };
        const auto emphasisCommon=[&]{
            return QStringLiteral("<p:cBhvr><p:cTn id=\"%1\" dur=\"%2\" fill=\"%3\"%4%5%6%7/>%8</p:cBhvr>")
                .arg(visibilityId).arg(o.durationMs)
                .arg(o.holdFinal?QStringLiteral("hold"):QStringLiteral("remove"))
                .arg(o.autoReverse?QStringLiteral(" autoRev=\"1\""):QString())
                .arg(o.repeatCount>1?QStringLiteral(" repeatCount=\"%1\"").arg(o.repeatCount*1000):QString())
                .arg(o.smoothStart?QStringLiteral(" accel=\"%1\"").arg(o.smoothStart*1000):QString())
                .arg(o.smoothEnd?QStringLiteral(" decel=\"%1\"").arg(o.smoothEnd*1000):QString()).arg(target);
        };
        if(!o.motionPath.isEmpty()){
            presetId=0;presetSubtype=0;
            behavior=QStringLiteral("<p:animMotion origin=\"layout\" pathEditMode=\"relative\" path=\"%1\">%2</p:animMotion>")
                .arg(o.motionPath,emphasisCommon());
        }else if(o.spinDegrees||o.scalePercent){
            presetId=o.spinDegrees?8:6;
            const auto common=emphasisCommon();
            if(o.spinDegrees)behavior=QStringLiteral("<p:animRot by=\"%1\">%2</p:animRot>").arg(o.spinDegrees*60000).arg(common);
            else behavior=QStringLiteral("<p:animScale>%1<p:by x=\"%2\" y=\"%2\"/></p:animScale>").arg(common).arg(o.scalePercent*1000);
        }else if(presetId==2){
            const bool horizontal=o.filter==AnimationFilter::FlyLeft||o.filter==AnimationFilter::FlyRight;
            const auto property=horizontal?QStringLiteral("ppt_x"):QStringLiteral("ppt_y");
            const auto outside=o.filter==AnimationFilter::FlyLeft?QStringLiteral("0-#ppt_w/2"):
                o.filter==AnimationFilter::FlyRight?QStringLiteral("1+#ppt_w/2"):
                o.filter==AnimationFilter::FlyTop?QStringLiteral("0-#ppt_h/2"):QStringLiteral("1+#ppt_h/2");
            behavior+=animate(property,outside,QStringLiteral("#")+property);
        }else if(presetId==23){
            behavior+=animate(QStringLiteral("ppt_w"),QStringLiteral("0"),QStringLiteral("#ppt_w"));
            behavior+=animate(QStringLiteral("ppt_h"),QStringLiteral("0"),QStringLiteral("#ppt_h"));
        }else if (timedEffect(o)) {
            if(o.filter==AnimationFilter::TurnAndGrow){
                // Use the same native preset 31 channels as the imported
                // reference: zero size -> native size, 90 degrees -> zero,
                // plus fade. Numeric keyframes are not string formulas.
                auto grow=[&](const QString& prop,const QString& from,const QString& to,bool formula){
                    const int id=nextId++;
                    const auto tag=formula?QStringLiteral("strVal"):QStringLiteral("fltVal");
                    return QStringLiteral("<p:anim calcmode=\"lin\" valueType=\"num\"><p:cBhvr><p:cTn id=\"%1\" dur=\"%2\" fill=\"hold\"/>%3<p:attrNameLst><p:attrName>%4</p:attrName></p:attrNameLst></p:cBhvr><p:tavLst><p:tav tm=\"0\"><p:val><p:fltVal val=\"%5\"/></p:val></p:tav><p:tav tm=\"100000\"><p:val><p:%6 val=\"%7\"/></p:val></p:tav></p:tavLst></p:anim>")
                        .arg(id).arg(o.durationMs).arg(target,prop,from,tag,to);
                };
                behavior+=grow(QStringLiteral("ppt_w"),QStringLiteral("0"),QStringLiteral("#ppt_w"),true);
                behavior+=grow(QStringLiteral("ppt_h"),QStringLiteral("0"),QStringLiteral("#ppt_h"),true);
                behavior+=grow(QStringLiteral("style.rotation"),QStringLiteral("90"),QStringLiteral("0"),false);
            }
            const int filterId=nextId++;
            const QString direction=o.exit?QStringLiteral("out"):QStringLiteral("in");
            behavior+=QStringLiteral("<p:animEffect transition=\"%1\" filter=\"%2\"><p:cBhvr><p:cTn id=\"%3\" dur=\"%4\"/>%5</p:cBhvr></p:animEffect>")
                .arg(direction,filter).arg(filterId).arg(o.durationMs).arg(target);
        }
        // Each click anchors a set of parallel time containers. Relative delays
        // are resolved by the plan; effect leaf node types retain editable trigger semantics.
        const QString trigger=o.trigger==AnimationTrigger::Click?QStringLiteral("clickEffect"):
            (o.trigger==AnimationTrigger::WithPrevious||o.trigger==AnimationTrigger::SlideStart)?QStringLiteral("withEffect"):QStringLiteral("afterEffect");
        children+=QStringLiteral(
            "<p:par><p:cTn id=\"%1\" fill=\"hold\"><p:stCondLst><p:cond delay=\"%2\"/></p:stCondLst><p:childTnLst>"
            "<p:par><p:cTn id=\"%3\" presetID=\"%4\" presetClass=\"%5\" presetSubtype=\"%6\" fill=\"hold\" nodeType=\"%7\">"
            "<p:stCondLst><p:cond delay=\"0\"/></p:stCondLst><p:childTnLst>%8</p:childTnLst></p:cTn></p:par>"
            "</p:childTnLst></p:cTn></p:par>")
            .arg(groupId).arg(plan[index].startMs).arg(effectId).arg(presetId)
            .arg(!o.motionPath.isEmpty()?QStringLiteral("path"):emphasisEffect(o)?QStringLiteral("emph"):o.exit?QStringLiteral("exit"):QStringLiteral("entr")).arg(presetSubtype).arg(trigger,behavior);
    }
    flush();
    const QString timing = QStringLiteral(
        "<p:timing xmlns:p=\"%1\"><p:tnLst><p:par>"
        "<p:cTn id=\"1\" dur=\"indefinite\" restart=\"never\" nodeType=\"tmRoot\"><p:childTnLst>"
        "<p:seq concurrent=\"1\" nextAc=\"seek\"><p:cTn id=\"2\" dur=\"indefinite\" nodeType=\"mainSeq\"><p:childTnLst>"
        "%2</p:childTnLst></p:cTn>"
        "<p:prevCondLst><p:cond evt=\"onPrev\" delay=\"0\"><p:tgtEl><p:sldTgt/></p:tgtEl></p:cond></p:prevCondLst>"
        "<p:nextCondLst><p:cond evt=\"onNext\" delay=\"0\"><p:tgtEl><p:sldTgt/></p:tgtEl></p:cond></p:nextCondLst>"
        "</p:seq></p:childTnLst></p:cTn></p:par></p:tnLst></p:timing>").arg(P).arg(sequence);
    text.insert(scan.insertion, timing);
    const auto after = scanAnimation(text);
    if (!after.error.isEmpty() || !after.hasTiming || after.shapes.size() != scan.shapes.size())
        return fail(QStringLiteral("XML animation đầu ra không qua kiểm tra."));
    *output = text.toUtf8(); return {true, {}};
}
Result clearAnimationXml(const QByteArray& xml,QByteArray* output){
    if(!output)return fail(QStringLiteral("Thiếu bộ đệm đầu ra."));
    QString text=QString::fromUtf8(xml);
    if(text.toUtf8()!=xml)return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
    const auto before=scanAnimation(text);
    if(!before.error.isEmpty())return fail(before.error);
    if(!before.hasTiming)return fail(QStringLiteral("Slide không có timing để xóa."));
    if(before.timingStart<0||before.timingEnd<=before.timingStart)return fail(QStringLiteral("Không xác minh được phạm vi timing."));
    text.remove(before.timingStart,before.timingEnd-before.timingStart);
    const auto after=scanAnimation(text);
    if(!after.error.isEmpty()||after.hasTiming||after.shapes.size()!=before.shapes.size())return fail(QStringLiteral("XML sau xóa timing không qua kiểm tra."));
    *output=text.toUtf8();return {true,{}};
}
namespace {
// Compare the entire timing tree, not just recognized preset IDs. Namespace
// prefixes and attribute order may differ; unknown elements/attributes must not.
QStringList timingTokens(const QString& slideXml){
    QXmlStreamReader r(slideXml);QStringList tokens;
    int depth=0;bool inside=false;
    while(!r.atEnd()){
        r.readNext();
        if(r.isDTD())return {};
        if(inside&&(r.isComment()||r.isProcessingInstruction()))return {};
        if(r.isStartElement()){
            ++depth;
            if(depth==2&&r.namespaceUri()==P&&r.name()==QLatin1String("timing"))inside=true;
            if(!inside)continue;
            if(r.namespaceUri()!=P)return {};
            tokens<<QStringLiteral("+")+r.name().toString();
            QStringList attributes;
            for(const auto& a:r.attributes()){
                if(!a.namespaceUri().isEmpty())return {};
                attributes<<a.name().toString()+QLatin1Char('=')+a.value().toString();
            }
            attributes.sort();tokens<<QString::number(attributes.size());tokens.append(attributes);
        }else if(r.isEndElement()){
            if(inside)tokens<<QStringLiteral("-")+r.name().toString();
            if(depth==2)inside=false;
            --depth;
        }else if(inside&&r.isCharacters()&&!r.isWhitespace())tokens<<QStringLiteral("#")+r.text().toString();
    }
    return r.hasError()?QStringList{}:tokens;
}
}
Result readAnimationSequenceXml(const QByteArray& xml,QList<AnimationOptions>* effects){
    const auto unsupported=[](){return fail(QStringLiteral("Animation hiện có không thuộc cấu trúc chỉnh sửa đã xác minh. Giữ nguyên hoặc chủ động chọn Thay danh sách."));};
    if(!effects)return unsupported();
    const QString text=QString::fromUtf8(xml);
    if(text.toUtf8()!=xml)return unsupported();
    const auto scan=scanAnimation(text);
    if(!scan.error.isEmpty()||!scan.hasTiming)return unsupported();
    // Parse in the context of the original slide to resolve inherited prefixes.
    QXmlStreamReader r(text);QStringList path;QList<AnimationOptions> decoded;
    QList<AnimationTiming> planned;
    AnimationOptions o;int leaf=0,absoluteStart=-1,groupStart=-1;
    while(!r.atEnd()){
        r.readNext();
        if(r.isStartElement()){
            const auto n=r.name().toString();path<<n;
            if(path.size()<2||path.at(1)!=QLatin1String("timing"))continue;
            if(r.namespaceUri()!=P)return unsupported();
            const auto attrs=r.attributes();
            if(path.size()==17&&n==QLatin1String("cTn")&&attrs.hasAttribute(QStringLiteral("presetID"))){
                if(leaf||decoded.size()>=100||groupStart<0)return unsupported();
                o=AnimationOptions{};o.durationMs=100;absoluteStart=groupStart;
                bool ok=false;const int preset=attrs.value(QStringLiteral("presetID")).toInt(&ok);
                if(!ok)return unsupported();
                const auto cls=attrs.value(QStringLiteral("presetClass"));
                if(cls!=QLatin1String("entr")&&cls!=QLatin1String("exit")&&cls!=QLatin1String("path")&&cls!=QLatin1String("emph"))return unsupported();
                if((cls==QLatin1String("path"))!=(preset==0))return unsupported();
                o.exit=cls==QLatin1String("exit");
                const auto trigger=attrs.value(QStringLiteral("nodeType"));
                if(trigger==QLatin1String("clickEffect"))o.trigger=AnimationTrigger::Click;
                else if(trigger==QLatin1String("withEffect"))o.trigger=decoded.isEmpty()?AnimationTrigger::SlideStart:AnimationTrigger::WithPrevious;
                else if(trigger==QLatin1String("afterEffect"))o.trigger=AnimationTrigger::AfterPrevious;
                else return unsupported();
                if(cls==QLatin1String("emph")){if(preset!=6&&preset!=8)return unsupported();}
                else switch(preset){
                case 0:break;
                case 1:break;
                case 10:o.fade=true;break;
                case 22:o.filter=AnimationFilter::Wipe;break;
                case 3:o.filter=AnimationFilter::Blinds;break;
                case 6:o.filter=AnimationFilter::Circle;break;
                case 8:o.filter=AnimationFilter::Diamond;break;
                case 9:o.filter=AnimationFilter::Dissolve;break;
                case 21:o.filter=AnimationFilter::Wheel;break;
                case 5:o.filter=AnimationFilter::Checkerboard;break;
                case 16:o.filter=AnimationFilter::Split;break;
                case 23:o.filter=AnimationFilter::Zoom;break;
                case 31:o.filter=AnimationFilter::TurnAndGrow;break;
                case 2:{
                    const auto subtype=attrs.value(QStringLiteral("presetSubtype"));
                    if(subtype==QLatin1String("8"))o.filter=AnimationFilter::FlyLeft;
                    else if(subtype==QLatin1String("2"))o.filter=AnimationFilter::FlyRight;
                    else if(subtype==QLatin1String("1"))o.filter=AnimationFilter::FlyTop;
                    else if(subtype==QLatin1String("4"))o.filter=AnimationFilter::FlyBottom;
                    else return unsupported();
                    break;
                }
                default:return unsupported();
                }
                leaf=path.size();
            }else if(!leaf&&path.size()==16&&n==QLatin1String("cond")&&path.at(14)==QLatin1String("stCondLst")){
                bool ok=false;groupStart=attrs.value(QStringLiteral("delay")).toInt(&ok);
                if(!ok||groupStart<0)return unsupported();
            }else if(leaf&&n==QLatin1String("animRot")){
                bool ok=false;const int amount=attrs.value(QStringLiteral("by")).toInt(&ok);
                if(!ok||amount%60000)return unsupported();o.spinDegrees=amount/60000;
            }else if(leaf&&n==QLatin1String("by")&&path.size()>1&&path.at(path.size()-2)==QLatin1String("animScale")){
                bool ok=false;const int amount=attrs.value(QStringLiteral("x")).toInt(&ok);
                if(!ok||amount%1000||attrs.value(QStringLiteral("x"))!=attrs.value(QStringLiteral("y")))return unsupported();
                o.scalePercent=amount/1000;
            }else if(leaf&&n==QLatin1String("animMotion")){
                o.motionPath=attrs.value(QStringLiteral("path")).toString();
                if(o.motionPath.isEmpty())return unsupported();
            }else if(leaf&&n==QLatin1String("spTgt")){
                bool ok=false;const unsigned id=attrs.value(QStringLiteral("spid")).toUInt(&ok);
                if(!ok||!id||(o.shapeId&&o.shapeId!=id))return unsupported();
                o.shapeId=id;
            }else if(leaf&&n==QLatin1String("cTn")&&path.size()>=3&&
                (path.at(path.size()-3)==QLatin1String("anim")||path.at(path.size()-3)==QLatin1String("animEffect")||path.at(path.size()-3)==QLatin1String("animMotion")||path.at(path.size()-3)==QLatin1String("animRot")||path.at(path.size()-3)==QLatin1String("animScale"))){
                bool ok=false;const int duration=attrs.value(QStringLiteral("dur")).toInt(&ok);
                if(!ok||duration<100||duration>10000)return unsupported();
                o.durationMs=duration;
                if(emphasisEffect(o)||path.at(path.size()-3)==QLatin1String("animScale")){
                    const auto reverse=attrs.value(QStringLiteral("autoRev"));
                    const auto fill=attrs.value(QStringLiteral("fill"));
                    if(!reverse.isEmpty()&&reverse!=QLatin1String("1"))return unsupported();
                    if(fill!=QLatin1String("hold")&&fill!=QLatin1String("remove"))return unsupported();
                    o.autoReverse=reverse==QLatin1String("1");o.holdFinal=fill==QLatin1String("hold");
                    const auto repeat=attrs.value(QStringLiteral("repeatCount"));
                    if(!repeat.isEmpty()){
                        bool ok=false;const int count=repeat.toInt(&ok);
                        if(!ok||count%1000||count<2000||count>20000)return unsupported();
                        o.repeatCount=count/1000;
                    }
                    auto readSmooth=[&](const QString& key,int& value){
                        const auto raw=attrs.value(key);if(raw.isEmpty())return true;
                        bool ok=false;const int n=raw.toInt(&ok);
                        if(!ok||n<0||n>100000||n%1000)return false;
                        value=n/1000;return true;
                    };
                    if(!readSmooth(QStringLiteral("accel"),o.smoothStart)||!readSmooth(QStringLiteral("decel"),o.smoothEnd))return unsupported();
                }
            }
        }else if(r.isEndElement()){
            if(leaf&&path.size()==leaf){
                int baseline=0;
                if(o.trigger!=AnimationTrigger::Click&&o.trigger!=AnimationTrigger::SlideStart){
                    if(planned.isEmpty())return unsupported();
                    baseline=o.trigger==AnimationTrigger::WithPrevious?planned.last().startMs:planned.last().endMs;
                }
                o.delayMs=absoluteStart-baseline;decoded.append(o);
                if(!planAnimation(decoded,&planned).ok)return unsupported();
                leaf=0;groupStart=-1;
            }
            if(!path.isEmpty())path.removeLast();
        }
    }
    if(r.hasError()||decoded.isEmpty()||leaf)return unsupported();
    QByteArray bare,generated;
    if(!clearAnimationXml(xml,&bare).ok||!patchAnimationSequenceXml(bare,decoded,&generated).ok)return unsupported();
    const QString regenerated=QString::fromUtf8(generated);const auto gs=scanAnimation(regenerated);
    if(!gs.error.isEmpty()||!gs.hasTiming)return unsupported();
    const auto originalTokens=timingTokens(text);
    if(originalTokens.isEmpty()||originalTokens!=timingTokens(regenerated))return unsupported();
    *effects=decoded;return {true,{}};
}
Result readAnimationSequence(const QString& source,int slide1,QList<AnimationOptions>* effects){
    QString error;const auto order=slideEntries(source,&error);
    if(slide1<1||slide1>order.size())return fail(error.isEmpty()?QStringLiteral("Slide không tồn tại."):error);
    ft::ZipReader z;QByteArray xml;
    if(!z.open(source,&error)||!read(z,order.at(slide1-1),&xml,&error))return fail(error);
    return readAnimationSequenceXml(xml,effects);
}
Result replaceAnimationSequenceXml(const QByteArray& xml,const QList<AnimationOptions>& effects,QByteArray* output){
    if(!output)return fail(QStringLiteral("Thiếu bộ đệm đầu ra."));
    QByteArray cleared, candidate;
    const auto removed=clearAnimationXml(xml,&cleared);
    if(!removed.ok)return removed;
    const auto added=patchAnimationSequenceXml(cleared,effects,&candidate);
    if(!added.ok)return added;
    *output=candidate;
    return {true,{}};
}
Result patchAnimationXml(const QByteArray& xml, const AnimationOptions& o, QByteArray* output) {
    return patchAnimationSequenceXml(xml, {o}, output);
}
QStringList masterEntries(const QString& source, QString* error) {
    auto bad = [&](const QString& why) { if (error) *error = why; return QStringList{}; };
    QString e;
    if (slideEntries(source, &e).isEmpty()) return bad(e);
    ft::ZipReader z;
    if (!z.open(source, &e)) return bad(e);
    QByteArray pres, rel;
    if (!read(z, QStringLiteral("ppt/presentation.xml"), &pres, &e) ||
        !read(z, QStringLiteral("ppt/_rels/presentation.xml.rels"), &rel, &e)) return bad(e);
    QHash<QString,QString> map;
    QXmlStreamReader rr(rel);
    while (!rr.atEnd()) {
        rr.readNext();
        if (rr.isDTD()) return bad(QStringLiteral("DTD không hỗ trợ."));
        if (!rr.isStartElement() || rr.namespaceUri() != PR || rr.name() != QLatin1String("Relationship")) continue;
        const auto a = rr.attributes();
        if (a.value(QStringLiteral("Type")) != R + QStringLiteral("/slideMaster")) continue;
        const QString id = a.value(QStringLiteral("Id")).toString();
        const QString raw = a.value(QStringLiteral("Target")).toString();
        const QString path = QDir::cleanPath(raw.startsWith(QLatin1Char('/')) ? raw.mid(1) : QStringLiteral("ppt/") + raw);
        if (id.isEmpty() || map.contains(id) || a.value(QStringLiteral("TargetMode")) == QLatin1String("External") ||
            !path.startsWith(QLatin1String("ppt/slideMasters/")) || !path.endsWith(QLatin1String(".xml")) || !z.find(path))
            return bad(QStringLiteral("Quan hệ master không hợp lệ."));
        map.insert(id,path);
    }
    if (rr.hasError()) return bad(rr.errorString());
    QStringList entries;
    QXmlStreamReader sr(pres);
    int depth=0, listDepth=-1;
    while (!sr.atEnd()) {
        sr.readNext();
        if (sr.isDTD()) return bad(QStringLiteral("DTD không hỗ trợ."));
        if (sr.isStartElement()) {
            ++depth;
            if (depth==2 && sr.namespaceUri()==P && sr.name()==QLatin1String("sldMasterIdLst")) listDepth=depth;
            if (listDepth>0 && depth==listDepth+1 && sr.namespaceUri()==P && sr.name()==QLatin1String("sldMasterId")) {
                const auto id=sr.attributes().value(R,QStringLiteral("id")).toString();
                if (!map.contains(id) || entries.contains(map.value(id))) return bad(QStringLiteral("Không xác minh được master."));
                entries << map.value(id);
            }
        } else if (sr.isEndElement()) { if (depth==listDepth) listDepth=-1; --depth; }
    }
    if (sr.hasError() || entries.isEmpty()) return bad(QStringLiteral("Không có danh sách Slide Master hợp lệ."));
    if (error) error->clear();
    return entries;
}
Result patchMasterBackground(const QByteArray& xml, const QString& rgb, QByteArray* output) {
    static const QRegularExpression hex(QStringLiteral("^[0-9A-Fa-f]{6}$"));
    if (!output || !hex.match(rgb).hasMatch()) return fail(QStringLiteral("Màu RGB không hợp lệ."));
    QString text=QString::fromUtf8(xml);
    if (text.toUtf8()!=xml) return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
    QXmlStreamReader xr(text);
    int depth=0, common=0, bgDepth=0;
    qsizetype insert=-1, oldStart=-1, oldEnd=-1;
    bool root=false, tree=false;
    auto tokenStart=[&]() -> qsizetype {
        const auto off=xr.characterOffset();
        if (off<=0 || off>text.size() || text.at(off-1)!=QLatin1Char('>')) return -1;
        return text.lastIndexOf(QLatin1Char('<'),off-1);
    };
    while (!xr.atEnd()) {
        xr.readNext();
        if (xr.isDTD()) return fail(QStringLiteral("DTD không hỗ trợ."));
        if (xr.isStartElement()) {
            ++depth;
            if (depth==1) {
                root=xr.namespaceUri()==P && xr.name()==QLatin1String("sldMaster");
                if (!root) return fail(QStringLiteral("Không phải Slide Master."));
            }
            if (depth==2 && xr.namespaceUri()==P && xr.name()==QLatin1String("cSld")) common=depth;
            if (common && depth==common+1) {
                if (xr.namespaceUri()!=P) return fail(QStringLiteral("Cấu trúc master mở rộng chưa hỗ trợ."));
                if (xr.name()==QLatin1String("bg")) {
                    if (oldStart>=0) return fail(QStringLiteral("Có nhiều nền master."));
                    oldStart=tokenStart(); bgDepth=depth;
                    if (oldStart<0) return fail(QStringLiteral("Không xác minh vị trí nền."));
                }
                if (xr.name()==QLatin1String("spTree")) { tree=true; insert=tokenStart(); }
            }
        } else if (xr.isEndElement()) {
            if (bgDepth && depth==bgDepth) { oldEnd=xr.characterOffset(); bgDepth=0; }
            if (common && depth==common) common=0;
            --depth;
        }
    }
    if (xr.hasError() || !root || !tree || insert<0 || (oldStart>=0 && (oldEnd<=oldStart || oldEnd>text.size())))
        return fail(QStringLiteral("XML master không hợp lệ."));
    const QString fragment=QStringLiteral("<p:bg xmlns:p=\"%1\" xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\"><p:bgPr><a:solidFill><a:srgbClr val=\"%2\"/></a:solidFill><a:effectLst/></p:bgPr></p:bg>").arg(P,rgb.toUpper());
    if (oldStart>=0) text.replace(oldStart,oldEnd-oldStart,fragment); else text.insert(insert,fragment);
    QXmlStreamReader verify(text);
    while (!verify.atEnd()) verify.readNext();
    if (verify.hasError()) return fail(QStringLiteral("XML đầu ra không hợp lệ."));
    *output=text.toUtf8(); return {true,{}};
}
static Result createPatchedEntryCopy(const QString& source, const QString& destination, const QString& entry,
                                const std::function<Result(const QByteArray&, QByteArray*)>& patch,
                                const QByteArray& expected) {
    if(!unchanged(source,expected))return staleSource();
    const QFileInfo dst(destination);
    if (!source.endsWith(QLatin1String(".pptx"), Qt::CaseInsensitive) || !destination.endsWith(QLatin1String(".pptx"), Qt::CaseInsensitive) ||
        dst.exists() || dst.isSymLink() || !QDir(dst.absolutePath()).exists())
        return fail(QStringLiteral("Chọn nguồn PPTX và tên PPTX mới chưa tồn tại."));
    QString error;
    ft::ZipReader original;
    if (!original.open(source, &error)) return fail(error);
    QByteArray xml, patched;
    if (!read(original, entry, &xml, &error)) return fail(error);
    const auto result = patch(xml, &patched);
    if (!result.ok) return result;
    QTemporaryDir temp(QDir(dst.absolutePath()).filePath(QStringLiteral(".DungOffice-ppt-XXXXXX")));
    if (!temp.isValid()) return fail(QStringLiteral("Không tạo được thư mục tạm."));
    const QString tmp = temp.filePath(QStringLiteral("copy.pptx"));
    if (!dung::word::replaceZipEntry(source, tmp, entry, patched, &error)) return fail(error);
    ft::ZipReader check;
    if (!check.open(tmp, &error) || check.entries().size() != original.entries().size()) return fail(QStringLiteral("Gói đầu ra không qua kiểm tra: ") + error);
    for (const auto& old : original.entries()) {
        const auto* now = check.find(old.name);
        if (!now) return fail(QStringLiteral("Mất mục: ") + old.name);
        if (old.name == entry) {
            QByteArray actual;
            if (!check.read(*now, &actual, &error, 32LL * 1024 * 1024) || actual != patched) return fail(QStringLiteral("Slide đầu ra không khớp."));
        } else if (old.crc != now->crc || old.usize != now->usize || old.csize != now->csize || old.method != now->method)
            return fail(QStringLiteral("Mục khác slide bị thay đổi: ") + old.name);
    }
    if (!unchanged(source,expected)) return staleSource();
    if (!QFile::rename(tmp, destination)) return fail(QStringLiteral("Không đặt được tên đích; không ghi đè."));
    return {true, {}};
}
static Result createPatchedCopy(const QString& source, const QString& destination, int slide1,
                                const std::function<Result(const QByteArray&, QByteArray*)>& patch,
                                const QByteArray& expectedSource) {
    const auto expected=expectedSource.isEmpty()?sourceFingerprint(source):expectedSource;
    if(!unchanged(source,expected))return staleSource();
    QString error;
    const auto slides=slideEntries(source,&error);
    if (slide1<1 || slide1>slides.size()) return fail(error.isEmpty()?QStringLiteral("Slide không tồn tại."):error);
    return createPatchedEntryCopy(source,destination,slides.at(slide1-1),patch,expected);
}
Result nativePictureRelationship(const QByteArray& xml,unsigned shapeId,QString* relationship){
    if(!relationship||!shapeId||xml.size()>32LL*1024*1024)return fail(QStringLiteral("Ảnh không hợp lệ."));
    const QString drawing=QStringLiteral("http://schemas.openxmlformats.org/drawingml/2006/main");
    QXmlStreamReader reader(xml);QStringList path;QString found,current;
    unsigned id=0;int matches=0,blips=0;
    bool picture=false,invalid=false;
    while(!reader.atEnd()){
        reader.readNext();if(reader.isDTD())return fail(QStringLiteral("Không hỗ trợ DTD."));
        if(reader.isStartElement()){
            path.append(reader.name().toString());
            const auto ns=reader.namespaceUri();
            if(path.size()>64)return fail(QStringLiteral("XML lồng quá sâu."));
            if(path.size()==1&&(ns!=P||path.first()!=QLatin1String("sld")))return fail(QStringLiteral("Không phải slide."));
            if(path.size()==4&&path[1]==QLatin1String("cSld")&&path[2]==QLatin1String("spTree")&&
               ns==P&&path[3]==QLatin1String("pic")){
                picture=true;id=0;current.clear();blips=0;invalid=false;
            }
            if(picture&&path.size()==6&&path[4]==QLatin1String("nvPicPr")&&
               path[5]==QLatin1String("cNvPr")&&ns==P){
                bool ok=false;const auto value=reader.attributes().value(QLatin1String("id")).toUInt(&ok);
                if(!ok||!value||id)invalid=true;else id=value;
            }
            if(picture&&path.size()==6&&path[4]==QLatin1String("blipFill")&&path[5]==QLatin1String("blip")&&ns==drawing){
                ++blips;current=reader.attributes().value(R,QStringLiteral("embed")).toString();
                if(reader.attributes().hasAttribute(R,QStringLiteral("link")))invalid=true;
            }
            // An SVG extension can override the embedded fallback raster.
            if(picture&&reader.name()==QLatin1String("svgBlip"))invalid=true;
        }else if(reader.isEndElement()){
            if(picture&&path.size()==4){
                if(id==shapeId){
                    if(++matches!=1||invalid||blips!=1||current.isEmpty())
                        return fail(QStringLiteral("Ảnh liên kết hoặc cấu trúc ảnh chưa hỗ trợ."));
                    found=current;
                }
                picture=false;
            }
            if(!path.isEmpty())path.removeLast();
        }
    }
    if(reader.hasError()||matches!=1)return fail(QStringLiteral("Không xác định được ảnh nhúng."));
    *relationship=found;return {true,{}};
}
Result nativePictureMedia(const QString& source,int slide1,unsigned shapeId,QString* media){
    if(!media)return fail(QStringLiteral("Thiếu đường dẫn ảnh."));
    QString error;const auto slides=slideEntries(source,&error);
    if(slide1<1||slide1>slides.size())return fail(error.isEmpty()?QStringLiteral("Slide không tồn tại."):error);
    ft::ZipReader zip;QByteArray slide,rels;
    const auto entry=slides[slide1-1];const QFileInfo info(entry);
    if(!zip.open(source,&error)||!read(zip,entry,&slide,&error)||
       !read(zip,info.path()+QStringLiteral("/_rels/")+info.fileName()+QStringLiteral(".rels"),&rels,&error))return fail(error);
    QString relation;const auto result=nativePictureRelationship(slide,shapeId,&relation);
    if(!result.ok)return result;
    QXmlStreamReader reader(rels);QString target;int matches=0;
    while(!reader.atEnd()){
        reader.readNext();if(reader.isDTD())return fail(QStringLiteral("Không hỗ trợ DTD."));
        if(!reader.isStartElement()||reader.namespaceUri()!=PR||reader.name()!=QLatin1String("Relationship"))continue;
        const auto attrs=reader.attributes();
        if(attrs.value(QLatin1String("Id"))!=relation)continue;
        if(++matches!=1||attrs.value(QLatin1String("Type"))!=R+QStringLiteral("/image")||
           attrs.value(QLatin1String("TargetMode"))==QLatin1String("External"))return fail(QStringLiteral("Quan hệ ảnh không hợp lệ."));
        const auto raw=attrs.value(QLatin1String("Target")).toString();
        if(raw.contains(QLatin1Char('\\'))||raw.contains(QLatin1Char(':'))||raw.contains(QLatin1Char('%'))||
           raw.contains(QLatin1Char('#'))||raw.contains(QLatin1Char('?')))return fail(QStringLiteral("Đường dẫn ảnh chưa hỗ trợ."));
        target=QDir::cleanPath(raw.startsWith('/')?raw.mid(1):info.path()+QStringLiteral("/")+raw);
    }
    const auto ext=QFileInfo(target).suffix().toLower();
    if(reader.hasError()||matches!=1||!target.startsWith(QLatin1String("ppt/media/"))||!zip.find(target)||
       (ext!="png"&&ext!="jpg"&&ext!="jpeg"))return fail(QStringLiteral("Chỉ hỗ trợ ảnh PNG hoặc JPEG nhúng trong PPTX."));
    *media=target;return {true,{}};
}
Result createNativePictureCopy(const QString& source,const QString& destination,int slide1,unsigned shapeId,
                               const QString& expectedMedia,const QByteArray& replacement,const QByteArray& expectedSource){
    const auto fingerprint=expectedSource.isEmpty()?sourceFingerprint(source):expectedSource;
    if(!unchanged(source,fingerprint))return staleSource();
    QString media;const auto resolved=nativePictureMedia(source,slide1,shapeId,&media);
    if(!resolved.ok)return resolved;
    if(media!=expectedMedia)return fail(QStringLiteral("Ảnh nguồn đã thay đổi."));
    if(replacement.isEmpty()||replacement.size()>32LL*1024*1024)return fail(QStringLiteral("Ảnh tối đa 32 MB."));
    QBuffer buffer;buffer.setData(replacement);buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);reader.setDecideFormatFromContent(true);
    const auto format=reader.format().toLower();const auto ext=QFileInfo(media).suffix().toLower();
    const auto size=reader.size();
    if((ext=="png"?format!="png":format!="jpeg"&&format!="jpg")||!size.isValid()||size.isEmpty()||
       qint64(size.width())*size.height()>40000000||reader.read().isNull())
        return fail(QStringLiteral("Ảnh lỗi, sai định dạng gốc hoặc vượt 40 triệu pixel."));
    return createPatchedEntryCopy(source,destination,media,[&](const QByteArray&,QByteArray* out){
        *out=replacement;return Result{true,{}};
    },fingerprint);
}
Result patchNativeAutomaticTiming(const QByteArray& xml,unsigned shapeId,int expectedDelay,int expectedDuration,int delay,int duration,QByteArray* output){
    if(!output||!shapeId||delay<0||delay>30000||duration<100||duration>10000)
        return fail(QStringLiteral("Thời lượng hoặc độ trễ không hợp lệ."));
    QVector<slideshow::PptxEntrance> before,after;
    if(!slideshow::pptxAutomaticEntrances(xml,&before))return fail(QStringLiteral("Timing gốc chưa hỗ trợ chỉnh sửa."));
    int index=-1;for(int i=0;i<before.size();++i)if(before[i].shapeId==shapeId)index=i;
    if(index<0)return fail(QStringLiteral("Không tìm thấy hiệu ứng."));
    const auto& target=before[index];
    if(target.delayMs!=expectedDelay||target.plan.durationMs!=expectedDuration||delay<target.baseDelayMs)
        return fail(QStringLiteral("Timing đã đổi hoặc độ trễ nhỏ hơn độ trễ nhóm."));
    if(delay==expectedDelay&&duration==expectedDuration){*output=xml;return {true,{}};}
    QSet<QString> wanted;
    wanted.insert(target.effectNodeId);
    for(const auto& id:target.durationNodeIds)wanted.insert(id);
    if(wanted.contains(QString())||wanted.size()!=target.durationNodeIds.size()+1||target.durationNodeIds.isEmpty())
        return fail(QStringLiteral("ID timing không duy nhất."));
    QString text=QString::fromUtf8(xml);
    if(text.toUtf8()!=xml||text.size()>32*1024*1024)return fail(QStringLiteral("XML không hỗ trợ."));
    struct Span{qsizetype start,length;int value;};
    QList<Span> spans;QSet<QString> seen,changedDur;
    QXmlStreamReader r(text);int depth=0,timing=0,effect=0,conditions=0,delayCount=0;
    auto capture=[&](const QString& name,int old,int value){
        const auto end=r.characterOffset();
        if(end<=0||end>text.size()||text.at(end-1)!=QLatin1Char('>'))return false;
        const auto begin=text.lastIndexOf(QLatin1Char('<'),end-1);
        if(begin<0)return false;
        bool ok=false;const auto actual=r.attributes().value(name).toInt(&ok);
        const QRegularExpression pattern(QStringLiteral("\\s%1\\s*=\\s*([\"'])([0-9]+)\\1").arg(name));
        const auto match=pattern.match(text.mid(begin,end-begin));
        if(!ok||actual!=old||!match.hasMatch()||match.captured(2).toInt()!=old)return false;
        if(old!=value)spans.append({begin+match.capturedStart(2),match.capturedLength(2),value});
        return true;
    };
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return fail(QStringLiteral("Không hỗ trợ DTD."));
        if(r.isStartElement()){
            ++depth;if(depth>64)return fail(QStringLiteral("XML lồng quá sâu."));
            if(depth==2&&r.namespaceUri()==P&&r.name()==QLatin1String("timing"))timing=depth;
            if(!timing||r.namespaceUri()!=P)continue;
            if(r.name()==QLatin1String("cTn")){
                const auto id=r.attributes().value(QLatin1String("id")).toString();
                if(wanted.contains(id)){
                    if(seen.contains(id))return fail(QStringLiteral("ID timing bị trùng."));
                    seen.insert(id);
                    if(id==target.effectNodeId)effect=depth;
                    else {
                        if(!effect||!capture(QStringLiteral("dur"),expectedDuration,duration))return fail(QStringLiteral("Không xác minh được thời lượng."));
                        changedDur.insert(id);
                    }
                }
            }
            if(effect&&depth==effect+1&&r.name()==QLatin1String("stCondLst"))conditions=depth;
            if(conditions&&depth==conditions+1&&r.name()==QLatin1String("cond")){
                if(++delayCount!=1||!capture(QStringLiteral("delay"),expectedDelay-target.baseDelayMs,delay-target.baseDelayMs))
                    return fail(QStringLiteral("Không xác minh được độ trễ."));
            }
        }else if(r.isEndElement()){
            if(depth==conditions)conditions=0;if(depth==effect)effect=0;if(depth==timing)timing=0;--depth;
        }
    }
    if(r.hasError()||seen!=wanted||delayCount!=1||changedDur.size()!=target.durationNodeIds.size())
        return fail(QStringLiteral("Không xác minh được toàn bộ timing."));
    std::sort(spans.begin(),spans.end(),[](const Span& a,const Span& b){return a.start>b.start;});
    for(const auto& span:spans)text.replace(span.start,span.length,QString::number(span.value));
    const auto patched=text.toUtf8();
    if(!slideshow::pptxAutomaticEntrances(patched,&after)||after.size()!=before.size())
        return fail(QStringLiteral("Timing sau sửa không hợp lệ."));
    for(int i=0;i<before.size();++i){
        const auto& a=before[i];const auto& b=after[i];
        if(a.shapeId!=b.shapeId||a.plan.kind!=b.plan.kind||a.plan.dx!=b.plan.dx||a.plan.dy!=b.plan.dy||
           a.turnAndGrow!=b.turnAndGrow||a.baseDelayMs!=b.baseDelayMs||a.effectNodeId!=b.effectNodeId||a.durationNodeIds!=b.durationNodeIds||
           b.delayMs!=(i==index?delay:a.delayMs)||b.plan.durationMs!=(i==index?duration:a.plan.durationMs))
            return fail(QStringLiteral("Hiệu ứng ngoài vùng sửa bị thay đổi."));
    }
    *output=patched;return {true,{}};
}
Result createNativeAutomaticTimingCopy(const QString& source,const QString& destination,int slide1,unsigned shapeId,int expectedDelay,int expectedDuration,int delay,int duration,const QByteArray& expectedSource){
    return createPatchedCopy(source,destination,slide1,[&](const QByteArray& xml,QByteArray* out){
        return patchNativeAutomaticTiming(xml,shapeId,expectedDelay,expectedDuration,delay,duration,out);
    },expectedSource);
}
Result patchNativeAutomaticTimingBatch(const QByteArray& xml,const QList<NativeTimingEdit>& edits,QByteArray* output){
    if(!output||edits.isEmpty()||edits.size()>32)return fail(QStringLiteral("Chọn từ 1 đến 32 hiệu ứng."));
    QByteArray current=xml;QSet<unsigned> seen;
    for(const auto& edit:edits){
        if(!edit.shapeId||seen.contains(edit.shapeId))return fail(QStringLiteral("Đối tượng timing bị trùng hoặc không hợp lệ."));
        seen.insert(edit.shapeId);
        QByteArray next;
        const auto result=patchNativeAutomaticTiming(current,edit.shapeId,edit.expectedDelay,edit.expectedDuration,edit.delay,edit.duration,&next);
        if(!result.ok)return result;
        current=std::move(next);
    }
    *output=std::move(current);return {true,{}};
}
Result createNativeAutomaticTimingBatchCopy(const QString& source,const QString& destination,int slide1,const QList<NativeTimingEdit>& edits,const QByteArray& expectedSource){
    return createPatchedCopy(source,destination,slide1,[&](const QByteArray& xml,QByteArray* out){
        return patchNativeAutomaticTimingBatch(xml,edits,out);
    },expectedSource);
}
namespace {
struct GeometrySpan { NativeGeometry object; qsizetype start[5]{-1,-1,-1,-1,-1},length[5]{}; bool rotationAttribute=false; };
bool sameGeometry(const NativeGeometry& a,const NativeGeometry& b){
    return a.shapeId==b.shapeId&&a.name==b.name&&a.kind==b.kind&&a.x==b.x&&a.y==b.y&&a.w==b.w&&a.h==b.h&&a.rotation==b.rotation;
}
bool validGeometry(const NativeGeometry& g){
    return g.x>=-1000000000LL&&g.x<=1000000000LL&&g.y>=-1000000000LL&&g.y<=1000000000LL&&
           g.w>0&&g.w<=1000000000LL&&g.h>0&&g.h<=1000000000LL&&
           g.rotation>=-21600000LL&&g.rotation<=21600000LL;
}
Result scanNativeGeometry(const QString& text,QList<GeometrySpan>* output){
    if(!output||text.size()>32*1024*1024)return fail(QStringLiteral("XML slide quá lớn."));
    const QString a=QStringLiteral("http://schemas.openxmlformats.org/drawingml/2006/main");
    QXmlStreamReader r(text);QList<GeometrySpan> result;QSet<unsigned> ids;
    int depth=0,common=0,tree=0,shape=0,nv=0,props=0,xfrm=0;
    bool root=false,unsupported=false,childOffset=false,childExtent=false;GeometrySpan current;
    auto readPair=[&](int index,const QString& key1,const QString& key2,qint64& v1,qint64& v2){
        const auto end=r.characterOffset();
        if(end<=0||end>text.size()||text.at(end-1)!=QLatin1Char('>'))return false;
        const auto begin=text.lastIndexOf(QLatin1Char('<'),end-1);
        if(begin<0||r.attributes().size()!=2)return false;
        const auto tag=text.mid(begin,end-begin);
        auto attr=[&](int i,const QString& key,qint64& value){
            if(current.start[i]>=0)return false;
            bool ok=false;value=r.attributes().value(key).toLongLong(&ok);if(!ok)return false;
            const QRegularExpression re(QStringLiteral("\\s%1\\s*=\\s*([\"'])(-?[0-9]+)\\1").arg(key));
            const auto match=re.match(tag);
            if(!match.hasMatch()||match.captured(2).toLongLong()!=value)return false;
            current.start[i]=begin+match.capturedStart(2);current.length[i]=match.capturedLength(2);return true;
        };
        return attr(index,key1,v1)&&attr(index+1,key2,v2);
    };
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return fail(QStringLiteral("Không hỗ trợ DTD."));
        if(r.isStartElement()){
            if(++depth>64)return fail(QStringLiteral("XML lồng quá sâu."));
            const auto ns=r.namespaceUri(),n=r.name();
            if(depth==1){root=ns==P&&n==QLatin1String("sld");if(!root)return fail(QStringLiteral("Không phải XML slide."));}
            if(depth==2&&ns==P&&n==QLatin1String("cSld"))common=depth;
            if(common&&depth==common+1&&ns==P&&n==QLatin1String("spTree"))tree=depth;
            if(tree&&depth==tree+1&&ns==P&&(n==QLatin1String("sp")||n==QLatin1String("pic")||n==QLatin1String("grpSp"))){
                shape=depth;current={};current.object.kind=n.toString();unsupported=false;childOffset=false;childExtent=false;
            }
            if(shape&&depth==shape+1&&ns==P&&(n==QLatin1String("nvSpPr")||n==QLatin1String("nvPicPr")||n==QLatin1String("nvGrpSpPr")))nv=depth;
            if(nv&&depth==nv+1&&ns==P&&n==QLatin1String("cNvPr")){
                bool ok=false;auto id=r.attributes().value(QLatin1String("id")).toUInt(&ok);
                if(!ok||!id||current.object.shapeId||ids.contains(id))return fail(QStringLiteral("ID đối tượng không duy nhất."));
                ids.insert(id);current.object.shapeId=id;current.object.name=r.attributes().value(QLatin1String("name")).toString();
            }
            if(shape&&depth==shape+1&&ns==P&&(n==QLatin1String("spPr")||n==QLatin1String("grpSpPr")))props=depth;
            if(props&&depth==props+1&&ns==a&&n==QLatin1String("xfrm")){
                xfrm=depth;
                const auto end=r.characterOffset();
                const auto begin=end>0&&end<=text.size()?text.lastIndexOf(QLatin1Char('<'),end-1):-1;
                if(current.start[4]>=0||begin<0||text.at(end-1)!=QLatin1Char('>')||end-begin<3||text.at(end-2)==QLatin1Char('/')){
                    unsupported=true;
                }else if(r.attributes().hasAttribute(QLatin1String("rot"))){
                    bool ok=false;current.object.rotation=r.attributes().value(QLatin1String("rot")).toLongLong(&ok);
                    const QRegularExpression re(QStringLiteral("\\srot\\s*=\\s*([\"'])(-?[0-9]+)\\1"));
                    const auto m=re.match(text.mid(begin,end-begin));
                    if(!ok||!m.hasMatch()||m.captured(2).toLongLong()!=current.object.rotation)unsupported=true;
                    else{
                        current.start[4]=begin+m.capturedStart(2);current.length[4]=m.capturedLength(2);
                        current.rotationAttribute=true;
                    }
                }else{
                    // Insert a new unqualified DrawingML rot attribute only
                    // when changing a previously unrotated transform.
                    current.start[4]=end-1;current.length[4]=0;
                }
            }
            if(xfrm&&depth==xfrm+1&&ns==a){
                if(n==QLatin1String("off")&&!readPair(0,QStringLiteral("x"),QStringLiteral("y"),current.object.x,current.object.y))unsupported=true;
                if(n==QLatin1String("ext")&&!readPair(2,QStringLiteral("cx"),QStringLiteral("cy"),current.object.w,current.object.h))unsupported=true;
                if(current.object.kind==QLatin1String("grpSp")&&(n==QLatin1String("chOff")||n==QLatin1String("chExt"))){
                    const auto attributes=r.attributes();bool first=false,second=false;
                    if(n==QLatin1String("chOff")){
                        attributes.value(QLatin1String("x")).toLongLong(&first);
                        attributes.value(QLatin1String("y")).toLongLong(&second);
                        if(childOffset||!first||!second)unsupported=true;
                        childOffset=true;
                    }else{
                        const auto w=attributes.value(QLatin1String("cx")).toLongLong(&first);
                        const auto h=attributes.value(QLatin1String("cy")).toLongLong(&second);
                        if(childExtent||!first||!second||w<=0||h<=0)unsupported=true;
                        childExtent=true;
                    }
                }
            }
        }else if(r.isEndElement()){
            if(depth==nv)nv=0;if(depth==props)props=0;if(depth==xfrm)xfrm=0;
            if(depth==shape){
                if(current.object.kind==QLatin1String("grpSp")&&(!childOffset||!childExtent))unsupported=true;
                if(!unsupported&&current.object.shapeId&&current.start[0]>=0&&current.start[1]>=0&&current.start[2]>=0&&current.start[3]>=0&&current.start[4]>=0&&validGeometry(current.object)){
                    if(result.size()>=10000)return fail(QStringLiteral("Quá nhiều đối tượng."));
                    result.append(current);
                }
                shape=0;
            }
            if(depth==tree)tree=0;if(depth==common)common=0;--depth;
        }
    }
    if(r.hasError()||!root)return fail(QStringLiteral("XML slide không hợp lệ."));
    *output=std::move(result);return {true,{}};
}
}
Result nativeGeometry(const QByteArray& xml,QList<NativeGeometry>* objects){
    if(!objects)return fail(QStringLiteral("Thiếu danh sách đối tượng."));
    const auto text=QString::fromUtf8(xml);if(text.toUtf8()!=xml)return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
    QList<GeometrySpan> spans;const auto scan=scanNativeGeometry(text,&spans);if(!scan.ok)return scan;
    QList<NativeGeometry> out;for(const auto& s:spans)out.append(s.object);
    *objects=std::move(out);return {true,{}};
}
Result patchNativeGeometry(const QByteArray& xml,const NativeGeometry& expected,const NativeGeometry& replacement,QByteArray* output){
    if(!output||!validGeometry(replacement)||expected.shapeId!=replacement.shapeId||
       expected.name!=replacement.name||expected.kind!=replacement.kind)return fail(QStringLiteral("Kích thước hoặc đối tượng không hợp lệ."));
    QString text=QString::fromUtf8(xml);if(text.toUtf8()!=xml)return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
    QList<GeometrySpan> spans;const auto scan=scanNativeGeometry(text,&spans);if(!scan.ok)return scan;
    int index=-1;for(int i=0;i<spans.size();++i)if(spans[i].object.shapeId==expected.shapeId)index=i;
    if(index<0||!sameGeometry(spans[index].object,expected))return fail(QStringLiteral("Đối tượng đã thay đổi; chọn lại."));
    const auto target=spans[index];const qint64 values[]{replacement.x,replacement.y,replacement.w,replacement.h,replacement.rotation};
    const qint64 oldValues[]{expected.x,expected.y,expected.w,expected.h,expected.rotation};
    // Replace only changed attributes, from the end to keep offsets valid.
    QList<int> order{0,1,2,3,4};std::sort(order.begin(),order.end(),[&](int a,int b){return target.start[a]>target.start[b];});
    for(const int i:order){
        if(values[i]==oldValues[i])continue;
        const QString value=i==4&&!target.rotationAttribute?
            QStringLiteral(" rot=\"%1\"").arg(values[i]):QString::number(values[i]);
        text.replace(target.start[i],target.length[i],value);
    }
    QList<GeometrySpan> verify;const auto checked=scanNativeGeometry(text,&verify);
    if(!checked.ok||verify.size()!=spans.size())return fail(QStringLiteral("Không xác minh được XML sau sửa."));
    for(int i=0;i<verify.size();++i)if(!sameGeometry(verify[i].object,i==index?replacement:spans[i].object))
        return fail(QStringLiteral("Đối tượng ngoài vùng sửa bị thay đổi."));
    *output=text.toUtf8();return {true,{}};
}
namespace {
struct LayerSpan { NativeLayer layer; qsizetype start=-1,end=-1; };
Result scanNativeLayers(const QString& text,QList<LayerSpan>* output){
    if(!output||text.size()>32*1024*1024)return fail(QStringLiteral("XML slide quá lớn."));
    QXmlStreamReader r(text);QList<LayerSpan> result;QSet<unsigned> ids;
    int depth=0,common=0,tree=0,shape=0,nv=0;
    bool root=false,seenTree=false,seenExt=false;LayerSpan current;
    while(!r.atEnd()){
        r.readNext();
        if(r.isDTD())return fail(QStringLiteral("Không hỗ trợ DTD."));
        if(r.isStartElement()){
            if(++depth>64)return fail(QStringLiteral("XML lồng quá sâu."));
            const auto ns=r.namespaceUri(),n=r.name();
            if(depth==1){root=ns==P&&n==QLatin1String("sld");if(!root)return fail(QStringLiteral("Không phải XML slide."));}
            if(depth==2&&ns==P&&n==QLatin1String("cSld"))common=depth;
            if(common&&depth==common+1&&ns==P&&n==QLatin1String("spTree")){
                if(seenTree)return fail(QStringLiteral("Cây đối tượng không duy nhất."));
                tree=depth;seenTree=true;
            }
            if(tree&&depth==tree+1){
                if(ns!=P)return fail(QStringLiteral("Có lớp đối tượng chưa hỗ trợ."));
                if(n==QLatin1String("nvGrpSpPr")||n==QLatin1String("grpSpPr")){
                    if(!result.isEmpty()||seenExt)return fail(QStringLiteral("Thứ tự cây đối tượng không hợp lệ."));
                }else if(n==QLatin1String("extLst"))seenExt=true;
                else{
                    if(seenExt||(n!=QLatin1String("sp")&&n!=QLatin1String("pic")&&n!=QLatin1String("grpSp")&&
                       n!=QLatin1String("cxnSp")&&n!=QLatin1String("graphicFrame")))
                        return fail(QStringLiteral("Có lớp đối tượng chưa hỗ trợ."));
                    const auto end=r.characterOffset();
                    const auto start=end>0&&end<=text.size()?text.lastIndexOf(QLatin1Char('<'),end-1):-1;
                    if(start<0||text.at(end-1)!=QLatin1Char('>'))return fail(QStringLiteral("Không xác định được lớp."));
                    shape=depth;current={};current.start=start;current.layer.kind=n.toString();
                }
            }
            if(shape&&depth==shape+1&&ns==P&&
               (n==QLatin1String("nvSpPr")||n==QLatin1String("nvPicPr")||n==QLatin1String("nvGrpSpPr")||
                n==QLatin1String("nvCxnSpPr")||n==QLatin1String("nvGraphicFramePr")))nv=depth;
            if(nv&&depth==nv+1&&ns==P&&n==QLatin1String("cNvPr")){
                bool ok=false;const auto id=r.attributes().value(QLatin1String("id")).toUInt(&ok);
                if(!ok||!id||current.layer.shapeId||ids.contains(id))return fail(QStringLiteral("ID lớp không duy nhất."));
                current.layer.shapeId=id;current.layer.name=r.attributes().value(QLatin1String("name")).toString();ids.insert(id);
            }
        }else if(r.isEndElement()){
            if(depth==nv)nv=0;
            if(depth==shape){
                current.end=r.characterOffset();
                if(!current.layer.shapeId||current.end<=current.start||current.end>text.size()||
                   text.at(current.end-1)!=QLatin1Char('>')||result.size()>=10000)return fail(QStringLiteral("Lớp không hợp lệ."));
                result.append(current);shape=0;
            }
            if(depth==tree)tree=0;if(depth==common)common=0;--depth;
        }
    }
    if(r.hasError()||!root||!seenTree)return fail(QStringLiteral("XML slide không hợp lệ."));
    *output=std::move(result);return {true,{}};
}
}
Result nativeLayers(const QByteArray& xml,QList<NativeLayer>* layers){
    if(!layers)return fail(QStringLiteral("Thiếu danh sách lớp."));
    const auto text=QString::fromUtf8(xml);if(text.toUtf8()!=xml)return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
    QList<LayerSpan> spans;const auto result=scanNativeLayers(text,&spans);if(!result.ok)return result;
    QList<NativeLayer> list;for(const auto& span:spans)list.append(span.layer);
    *layers=std::move(list);return {true,{}};
}
Result patchNativeLayerOrder(const QByteArray& xml,unsigned shapeId,unsigned adjacentId,int direction,QByteArray* output){
    if(!output||!shapeId||!adjacentId||(direction!=1&&direction!=-1))return fail(QStringLiteral("Lệnh đổi lớp không hợp lệ."));
    QString text=QString::fromUtf8(xml);if(text.toUtf8()!=xml)return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
    QList<LayerSpan> spans;const auto result=scanNativeLayers(text,&spans);if(!result.ok)return result;
    int index=-1;for(int i=0;i<spans.size();++i)if(spans[i].layer.shapeId==shapeId)index=i;
    if(index<0||index+direction<0||index+direction>=spans.size()||spans[index+direction].layer.shapeId!=adjacentId)
        return fail(QStringLiteral("Lớp đã thay đổi hoặc không còn lớp liền kề."));
    const int first=qMin(index,index+direction),second=first+1;
    const auto a=spans[first],b=spans[second];
    if(a.end>b.start)return fail(QStringLiteral("Vùng XML bị chồng."));
    const auto firstXml=text.mid(a.start,a.end-a.start),secondXml=text.mid(b.start,b.end-b.start);
    const auto gap=text.mid(a.end,b.start-a.end);
    if(!gap.trimmed().isEmpty())return fail(QStringLiteral("Có dữ liệu xen giữa hai lớp; chưa đổi thứ tự."));
    const QString original=text;
    text.replace(a.start,b.end-a.start,secondXml+gap+firstXml);
    QList<LayerSpan> after;
    if(!scanNativeLayers(text,&after).ok||after.size()!=spans.size())return fail(QStringLiteral("Không xác minh được lớp mới."));
    for(int i=0;i<after.size();++i){
        const int old=i==first?second:i==second?first:i;
        if(after[i].layer.shapeId!=spans[old].layer.shapeId||
           text.mid(after[i].start,after[i].end-after[i].start)!=original.mid(spans[old].start,spans[old].end-spans[old].start))
            return fail(QStringLiteral("Nội dung lớp bị thay đổi."));
    }
    *output=text.toUtf8();return {true,{}};
}
Result createNativeLayerOrderCopy(const QString& source,const QString& destination,int slide1,unsigned shapeId,unsigned adjacentId,int direction,const QByteArray& expectedSource){
    return createPatchedCopy(source,destination,slide1,[&](const QByteArray& xml,QByteArray* out){
        return patchNativeLayerOrder(xml,shapeId,adjacentId,direction,out);
    },expectedSource);
}
Result planNativeAlignment(const QList<NativeGeometry>& objects,NativeAlignment alignment,QList<NativeGeometryEdit>* edits){
    if(!edits||objects.size()<2||objects.size()>32)return fail(QStringLiteral("Chọn từ 2 đến 32 đối tượng."));
    QSet<unsigned> ids;
    qint64 left=objects.first().x,top=objects.first().y,right=left,bottom=top;
    for(const auto& g:objects){
        if(!validGeometry(g)||!g.shapeId||ids.contains(g.shapeId)||g.rotation%21600000!=0)
            return fail(QStringLiteral("Chỉ căn các đối tượng có hình học trực tiếp, không xoay."));
        ids.insert(g.shapeId);left=qMin(left,g.x);top=qMin(top,g.y);
        right=qMax(right,g.x+g.w);bottom=qMax(bottom,g.y+g.h);
    }
    QList<NativeGeometryEdit> result;
    for(const auto& g:objects){
        auto changed=g;
        switch(alignment){
        case NativeAlignment::Left:changed.x=left;break;
        case NativeAlignment::Center:changed.x=left+(right-left-g.w)/2;break;
        case NativeAlignment::Right:changed.x=right-g.w;break;
        case NativeAlignment::Top:changed.y=top;break;
        case NativeAlignment::Middle:changed.y=top+(bottom-top-g.h)/2;break;
        case NativeAlignment::Bottom:changed.y=bottom-g.h;break;
        default:return fail(QStringLiteral("Kiểu căn không hợp lệ."));
        }
        if(!validGeometry(changed))return fail(QStringLiteral("Tọa độ mới vượt giới hạn."));
        if(!sameGeometry(g,changed))result.append({g,changed});
    }
    *edits=std::move(result);return {true,{}};
}
Result patchNativeGeometryBatch(const QByteArray& xml,const QList<NativeGeometryEdit>& edits,QByteArray* output){
    if(!output||edits.isEmpty()||edits.size()>32)return fail(QStringLiteral("Không có thay đổi hợp lệ hoặc vượt giới hạn."));
    QSet<unsigned> ids;QByteArray candidate=xml;
    for(const auto& edit:edits){
        if(ids.contains(edit.expected.shapeId))return fail(QStringLiteral("Đối tượng bị chọn trùng."));
        ids.insert(edit.expected.shapeId);
        QByteArray next;const auto result=patchNativeGeometry(candidate,edit.expected,edit.replacement,&next);
        if(!result.ok)return result;
        candidate=std::move(next);
    }
    *output=std::move(candidate);return {true,{}};
}
Result createNativeGeometryBatchCopy(const QString& source,const QString& destination,int slide1,const QList<NativeGeometryEdit>& edits,const QByteArray& expectedSource){
    return createPatchedCopy(source,destination,slide1,[&](const QByteArray& xml,QByteArray* out){
        return patchNativeGeometryBatch(xml,edits,out);
    },expectedSource);
}
Result createNativeGeometryCopy(const QString& source,const QString& destination,int slide1,const NativeGeometry& expected,const NativeGeometry& replacement,const QByteArray& expectedSource){
    return createPatchedCopy(source,destination,slide1,[&](const QByteArray& xml,QByteArray* out){
        return patchNativeGeometry(xml,expected,replacement,out);
    },expectedSource);
}
namespace {
struct TextRunSpan { NativeTextRun run; qsizetype start=-1,end=-1; qsizetype styleStart=-1,styleEnd=-1; NativeTextStyle style; };
Result scanNativeText(const QString& text,QList<TextRunSpan>* spans){
    if(!spans||text.size()>32*1024*1024)return fail(QStringLiteral("XML slide quá lớn."));
    const QString a=QStringLiteral("http://schemas.openxmlformats.org/drawingml/2006/main");
    QXmlStreamReader r(text);QList<TextRunSpan> found;QSet<unsigned> ids;
    int depth=0,common=0,tree=0,shape=0,nv=0,body=0,paragraph=0,run=0,leaf=0;
    QList<int> groups;
    bool root=false,unsupportedLeaf=false;unsigned id=0;QString name;TextRunSpan current,format;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return fail(QStringLiteral("Không hỗ trợ DTD."));
        if(r.isStartElement()){
            if(++depth>64)return fail(QStringLiteral("XML lồng quá sâu."));
            const auto ns=r.namespaceUri(),n=r.name();
            if(depth==1){root=ns==P&&n==QLatin1String("sld");if(!root)return fail(QStringLiteral("Không phải XML slide."));}
            if(depth==2&&ns==P&&n==QLatin1String("cSld"))common=depth;
            if(common&&depth==common+1&&ns==P&&n==QLatin1String("spTree"))tree=depth;
            const int container=groups.isEmpty()?tree:groups.last();
            if(container&&depth==container+1&&ns==P){
                if(n==QLatin1String("grpSp"))groups.append(depth);
                else if(n==QLatin1String("sp")){shape=depth;id=0;name.clear();}
            }
            if(shape&&depth==shape+1&&ns==P&&n==QLatin1String("nvSpPr"))nv=depth;
            if(nv&&depth==nv+1&&ns==P&&n==QLatin1String("cNvPr")){
                bool ok=false;const unsigned value=r.attributes().value(QLatin1String("id")).toUInt(&ok);
                if(!ok||!value||id||ids.contains(value))return fail(QStringLiteral("ID đối tượng không duy nhất."));
                id=value;ids.insert(id);name=r.attributes().value(QLatin1String("name")).toString();
            }
            if(shape&&depth==shape+1&&ns==P&&n==QLatin1String("txBody"))body=depth;
            if(body&&depth==body+1&&ns==a&&n==QLatin1String("p"))paragraph=depth;
            if(paragraph&&depth==paragraph+1&&ns==a&&n==QLatin1String("r")){run=depth;format={};}
            if(run&&depth==run+1&&ns==a&&n==QLatin1String("rPr")){
                const auto end=r.characterOffset();
                const auto begin=end>0&&end<=text.size()?text.lastIndexOf(QLatin1Char('<'),end-1):-1;
                if(begin>=0&&text.at(end-1)==QLatin1Char('>')&&format.styleStart<0){
                    format.styleStart=begin;format.styleEnd=end;
                    const auto attrs=r.attributes();
                    bool ok=false;const auto sz=attrs.value(QLatin1String("sz")).toInt(&ok);
                    if(ok&&sz>=100&&sz<=400000)format.style.size=sz;
                    auto flag=[&](const QString& key){
                        const auto v=attrs.value(key);return v==QLatin1String("1")||v==QLatin1String("true")?1:
                            v==QLatin1String("0")||v==QLatin1String("false")?0:-1;
                    };
                    format.style.bold=flag(QStringLiteral("b"));format.style.italic=flag(QStringLiteral("i"));
                }
            }
            if(run&&depth==run+1&&ns==a&&n==QLatin1String("t")){
                if(!id)return fail(QStringLiteral("Thiếu ID văn bản."));
                const auto off=r.characterOffset();
                if(off<2||off>text.size()||text.at(off-1)!=QLatin1Char('>'))return fail(QStringLiteral("Không xác minh được vị trí chữ."));
                // Skip self-closing runs; their insertion needs a different XML edit.
                if(text.at(off-2)==QLatin1Char('/'))continue;
                leaf=depth;unsupportedLeaf=false;current=format;current.run={id,name,{}};current.start=off;current.end=-1;
            }else if(leaf)return fail(QStringLiteral("Đoạn chữ chứa XML lồng nhau."));
        }else if(leaf&&(r.isComment()||r.isProcessingInstruction()||r.isCDATA())){
            // Such runs contain markup that a text replacement would erase.
            // Leave them byte-identical and exclude them from editable runs.
            unsupportedLeaf=true;
        }else if(r.isCharacters()&&leaf){
            current.run.text+=r.text().toString();
            if(current.run.text.size()>65536)return fail(QStringLiteral("Đoạn chữ quá dài."));
        }else if(r.isEndElement()){
            if(leaf&&depth==leaf){
                current.end=text.lastIndexOf(QLatin1Char('<'),r.characterOffset()-1);
                if(current.end<current.start||found.size()>=10000)return fail(QStringLiteral("Không xác minh được đoạn chữ."));
                if(!unsupportedLeaf)found.append(current);leaf=0;
            }
            if(depth==run)run=0;if(depth==paragraph)paragraph=0;if(depth==body)body=0;
            if(depth==nv)nv=0;if(depth==shape)shape=0;
            if(!groups.isEmpty()&&depth==groups.last())groups.removeLast();
            if(depth==tree)tree=0;if(depth==common)common=0;
            --depth;
        }
    }
    if(r.hasError()||!root)return fail(QStringLiteral("XML slide không hợp lệ."));
    *spans=std::move(found);return {true,{}};
}
}
Result nativeTextRuns(const QByteArray& xml,QList<NativeTextRun>* runs){
    if(!runs)return fail(QStringLiteral("Thiếu danh sách chữ."));
    const auto text=QString::fromUtf8(xml);
    if(text.toUtf8()!=xml)return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
    QList<TextRunSpan> spans;const auto result=scanNativeText(text,&spans);
    if(!result.ok)return result;
    QList<NativeTextRun> out;for(const auto& span:spans)out.append(span.run);
    *runs=std::move(out);return {true,{}};
}
Result nativeTextStyles(const QByteArray& xml,QList<NativeTextStyle>* styles){
    if(!styles)return fail(QStringLiteral("Thiếu danh sách định dạng."));
    const auto text=QString::fromUtf8(xml);if(text.toUtf8()!=xml)return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
    QList<TextRunSpan> spans;const auto scan=scanNativeText(text,&spans);if(!scan.ok)return scan;
    QList<NativeTextStyle> result;for(const auto& span:spans)result.append(span.style);
    *styles=std::move(result);return {true,{}};
}
Result patchNativeTextStyle(const QByteArray& xml,int index,const NativeTextRun& expected,const NativeTextStyle& changes,QByteArray* output){
    if(!output||index<0||(changes.size!=-1&&(changes.size<100||changes.size>400000))||
       changes.bold< -1||changes.bold>1||changes.italic< -1||changes.italic>1)
        return fail(QStringLiteral("Định dạng chữ không hợp lệ."));
    QString text=QString::fromUtf8(xml);if(text.toUtf8()!=xml)return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
    QList<TextRunSpan> spans;const auto scan=scanNativeText(text,&spans);if(!scan.ok)return scan;
    if(index>=spans.size())return fail(QStringLiteral("Đoạn chữ không tồn tại."));
    const auto& span=spans[index];
    if(span.run.shapeId!=expected.shapeId||span.run.shapeName!=expected.shapeName||span.run.text!=expected.text||
       span.styleStart<0||span.styleEnd<=span.styleStart||span.styleEnd>span.start)
        return fail(QStringLiteral("Đoạn chữ đã đổi hoặc chưa có định dạng trực tiếp."));
    QString tag=text.mid(span.styleStart,span.styleEnd-span.styleStart);
    auto set=[&](const QString& key,int value){
        if(value<0)return true;
        // Tokenize quoted attributes rather than matching text inside a
        // different attribute value (e.g. language or hyperlink metadata).
        const QRegularExpression token(QStringLiteral(R"re(\s+([\w:.-]+)\s*=\s*(["'])(.*?)\2)re"));
        auto matches=token.globalMatch(tag);int count=0;qsizetype start=-1,length=0;
        while(matches.hasNext()){
            const auto m=matches.next();if(m.captured(1)!=key)continue;
            ++count;start=m.capturedStart(3);length=m.capturedLength(3);
        }
        if(count>1)return false;
        if(count==1)tag.replace(start,length,QString::number(value));
        else{
            const int end=tag.endsWith(QLatin1String("/>"))?2:1;
            tag.insert(tag.size()-end,QStringLiteral(" %1=\"%2\"").arg(key).arg(value));
        }
        return true;
    };
    if(!set(QStringLiteral("sz"),changes.size)||!set(QStringLiteral("b"),changes.bold)||!set(QStringLiteral("i"),changes.italic))
        return fail(QStringLiteral("Thuộc tính định dạng không duy nhất."));
    text.replace(span.styleStart,span.styleEnd-span.styleStart,tag);
    QList<TextRunSpan> after;const auto checked=scanNativeText(text,&after);
    if(!checked.ok||after.size()!=spans.size())return fail(QStringLiteral("XML định dạng sau sửa không hợp lệ."));
    for(int i=0;i<after.size();++i){
        const auto& a=after[i];const auto& b=spans[i];
        if(a.run.shapeId!=b.run.shapeId||a.run.shapeName!=b.run.shapeName||a.run.text!=b.run.text||
           a.style.size!=(i==index&&changes.size>=0?changes.size:b.style.size)||
           a.style.bold!=(i==index&&changes.bold>=0?changes.bold:b.style.bold)||
           a.style.italic!=(i==index&&changes.italic>=0?changes.italic:b.style.italic))
            return fail(QStringLiteral("Định dạng ngoài vùng sửa bị thay đổi."));
    }
    *output=text.toUtf8();return {true,{}};
}
Result createNativeTextStyleCopy(const QString& source,const QString& destination,int slide1,int index,const NativeTextRun& expected,const NativeTextStyle& changes,const QByteArray& expectedSource){
    return createPatchedCopy(source,destination,slide1,[&](const QByteArray& xml,QByteArray* out){
        return patchNativeTextStyle(xml,index,expected,changes,out);
    },expectedSource);
}
Result patchNativeTextBatch(const QByteArray& xml,const QList<NativeTextEdit>& edits,QByteArray* output){
    if(!output||edits.isEmpty()||edits.size()>256)return fail(QStringLiteral("Chọn từ 1 đến 256 đoạn chữ."));
    QString text=QString::fromUtf8(xml);if(text.toUtf8()!=xml)return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
    QList<TextRunSpan> spans;const auto scan=scanNativeText(text,&spans);if(!scan.ok)return scan;
    QHash<int,QString> replacements;QList<int> order;
    qint64 total=0;
    for(const auto& edit:edits){
        if(edit.index<0||edit.index>=spans.size()||replacements.contains(edit.index)||
           edit.replacement.size()>65536||edit.replacement.contains(QLatin1Char('\n'))||edit.replacement.contains(QLatin1Char('\r')))
            return fail(QStringLiteral("Đoạn chữ không hợp lệ hoặc bị trùng."));
        const auto& original=spans[edit.index].run;
        if(original.shapeId!=edit.expected.shapeId||original.shapeName!=edit.expected.shapeName||original.text!=edit.expected.text)
            return fail(QStringLiteral("Đoạn chữ đã thay đổi; chọn lại."));
        total+=edit.replacement.size();if(total>1024*1024)return fail(QStringLiteral("Nội dung sửa quá lớn."));
        replacements.insert(edit.index,edit.replacement);order.append(edit.index);
    }
    std::sort(order.begin(),order.end(),[&](int a,int b){return spans[a].start>spans[b].start;});
    for(int i:order)if(spans[i].run.text!=replacements.value(i))
        text.replace(spans[i].start,spans[i].end-spans[i].start,replacements.value(i).toHtmlEscaped());
    QList<TextRunSpan> verify;const auto checked=scanNativeText(text,&verify);
    if(!checked.ok||verify.size()!=spans.size())return fail(QStringLiteral("XML sau sửa không hợp lệ."));
    for(int i=0;i<verify.size();++i)
        if(verify[i].run.shapeId!=spans[i].run.shapeId||verify[i].run.shapeName!=spans[i].run.shapeName||
           verify[i].run.text!=replacements.value(i,spans[i].run.text))
            return fail(QStringLiteral("Chữ hoặc ID ngoài vùng sửa bị thay đổi."));
    *output=text.toUtf8();return {true,{}};
}
Result createNativeTextBatchCopy(const QString& source,const QString& destination,int slide1,const QList<NativeTextEdit>& edits,const QByteArray& expectedSource){
    return createPatchedCopy(source,destination,slide1,[&](const QByteArray& xml,QByteArray* out){
        return patchNativeTextBatch(xml,edits,out);
    },expectedSource);
}
Result patchNativeTextRun(const QByteArray& xml,int index,const NativeTextRun& expected,const QString& replacement,QByteArray* output){
    if(!output||replacement.size()>65536||replacement.contains(QLatin1Char('\n'))||replacement.contains(QLatin1Char('\r')))
        return fail(QStringLiteral("Chỉ sửa một đoạn chữ trên cùng dòng; tối đa 65536 ký tự."));
    QString text=QString::fromUtf8(xml);if(text.toUtf8()!=xml)return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
    QList<TextRunSpan> spans;const auto scan=scanNativeText(text,&spans);
    if(!scan.ok)return scan;
    if(index<0||index>=spans.size())return fail(QStringLiteral("Đoạn chữ không tồn tại."));
    const auto target=spans[index];
    if(target.run.shapeId!=expected.shapeId||target.run.shapeName!=expected.shapeName||target.run.text!=expected.text)
        return fail(QStringLiteral("Đoạn chữ đã thay đổi; chọn lại."));
    text.replace(target.start,target.end-target.start,replacement.toHtmlEscaped());
    QList<TextRunSpan> verify;const auto result=scanNativeText(text,&verify);
    if(!result.ok||verify.size()!=spans.size())return fail(QStringLiteral("XML sau sửa không hợp lệ."));
    for(int i=0;i<verify.size();++i)
        if(verify[i].run.shapeId!=spans[i].run.shapeId||verify[i].run.shapeName!=spans[i].run.shapeName||
           verify[i].run.text!=(i==index?replacement:spans[i].run.text))return fail(QStringLiteral("Chữ hoặc ID ngoài vùng sửa bị thay đổi."));
    *output=text.toUtf8();return {true,{}};
}
Result createNativeTextCopy(const QString& source,const QString& destination,int slide1,int index,const NativeTextRun& expected,const QString& replacement,const QByteArray& expectedSource){
    return createPatchedCopy(source,destination,slide1,[&](const QByteArray& xml,QByteArray* out){
        return patchNativeTextRun(xml,index,expected,replacement,out);
    },expectedSource);
}
// The same verified insertion point and globally unique shape ID are used
// for text, geometry and embedded images.
static Result nativeInsertionPoint(const QByteArray& xml,qsizetype* offset,unsigned* nextId){
    const QString text=QString::fromUtf8(xml);
    if(text.toUtf8()!=xml||text.size()>32*1024*1024)return fail(QStringLiteral("XML không hỗ trợ."));
    QXmlStreamReader r(text);int depth=0,common=0,tree=0,trees=0;unsigned maxId=0;
    qsizetype insert=-1;QSet<unsigned> ids;
    bool root=false;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return fail(QStringLiteral("Không hỗ trợ DTD."));
        if(r.isStartElement()){
            if(++depth>64)return fail(QStringLiteral("XML lồng quá sâu."));
            const auto ns=r.namespaceUri(),n=r.name();
            if(depth==1){root=ns==P&&n==QLatin1String("sld");if(!root)return fail(QStringLiteral("Không phải slide."));}
            if(depth==2&&ns==P&&n==QLatin1String("cSld"))common=depth;
            if(common&&depth==common+1&&ns==P&&n==QLatin1String("spTree")){tree=depth;++trees;}
            if(tree&&depth==tree+1&&ns==P&&n==QLatin1String("extLst")){
                const auto end=r.characterOffset();
                if(insert>=0||end<=0||end>text.size())return fail(QStringLiteral("Vị trí chèn không rõ."));
                insert=text.lastIndexOf(QLatin1Char('<'),end-1);
                if(insert<0)return fail(QStringLiteral("Vị trí chèn không rõ."));
            }
            if(ns==P&&n==QLatin1String("cNvPr")){
                bool ok=false;const auto id=r.attributes().value("id").toUInt(&ok);
                if(!ok||!id||ids.contains(id))return fail(QStringLiteral("ID hình không duy nhất."));
                ids.insert(id);maxId=qMax(maxId,id);
            }
        }else if(r.isEndElement()){
            if(tree&&depth==tree){
                if(insert<0){
                    const auto end=r.characterOffset();
                    if(end<=0||end>text.size())return fail(QStringLiteral("Vị trí chèn không rõ."));
                    insert=text.lastIndexOf(QLatin1Char('<'),end-1);
                    if(insert<0||text.mid(insert,2)!=QLatin1String("</"))return fail(QStringLiteral("Cây hình không hợp lệ."));
                }
                tree=0;
            }
            if(depth==common)common=0;
            --depth;
        }
    }
    if(r.hasError()||!root||trees!=1||insert<0||maxId>=1000000000U)return fail(QStringLiteral("Không đọc được cây hình."));
    *offset=insert;*nextId=maxId+1;return {true,{}};
}
Result patchNativePictureXml(const QByteArray& xml,const NativeShapeOptions& o,const QString& relation,QByteArray* output){
    static const QRegularExpression rid(QStringLiteral("^[A-Za-z_][A-Za-z0-9_.-]{0,100}$"));
    if(!output||!rid.match(relation).hasMatch()||o.x< -1000000000LL||o.x>1000000000LL||
       o.y< -1000000000LL||o.y>1000000000LL||o.w<=0||o.w>1000000000LL||o.h<=0||o.h>1000000000LL)
        return fail(QStringLiteral("Vị trí hoặc ID ảnh không hợp lệ."));
    qsizetype insert=-1;unsigned id=0;
    const auto point=nativeInsertionPoint(xml,&insert,&id);if(!point.ok)return point;
    const auto fragment=QStringLiteral("<p:pic xmlns:p=\"%1\" xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" xmlns:r=\"%2\">"
        "<p:nvPicPr><p:cNvPr id=\"%3\" name=\"DungPicture %3\"/><p:cNvPicPr/><p:nvPr/></p:nvPicPr>"
        "<p:blipFill><a:blip r:embed=\"%4\"/><a:stretch><a:fillRect/></a:stretch></p:blipFill>"
        "<p:spPr><a:xfrm><a:off x=\"%5\" y=\"%6\"/><a:ext cx=\"%7\" cy=\"%8\"/></a:xfrm>"
        "<a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom><a:ln><a:noFill/></a:ln></p:spPr></p:pic>")
        .arg(P,R,QString::number(id),relation,QString::number(o.x),QString::number(o.y),QString::number(o.w),QString::number(o.h));
    QString text=QString::fromUtf8(xml);text.insert(insert,fragment);const auto bytes=text.toUtf8();
    QString actual;QList<NativeGeometry> objects;
    if(!nativePictureRelationship(bytes,id,&actual).ok||actual!=relation||!nativeGeometry(bytes,&objects).ok)
        return fail(QStringLiteral("Không xác minh được ảnh mới."));
    for(const auto& g:objects)if(g.shapeId==id&&g.kind=="pic"&&g.x==o.x&&g.y==o.y&&g.w==o.w&&g.h==o.h){
        *output=bytes;return {true,{}};
    }
    return fail(QStringLiteral("Hình học ảnh mới không khớp."));
}
Result createNativeInsertPictureCopy(const QString& source,const QString& destination,int slide1,
                                     const NativeShapeOptions& geometry,const QByteArray& image,const QByteArray& expectedSource){
    const auto fingerprint=expectedSource.isEmpty()?sourceFingerprint(source):expectedSource;
    if(!unchanged(source,fingerprint))return staleSource();
    if(image.isEmpty()||image.size()>32LL*1024*1024)return fail(QStringLiteral("Ảnh tối đa 32 MB."));
    QBuffer buffer;buffer.setData(image);buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);reader.setDecideFormatFromContent(true);
    const auto format=reader.format().toLower();const auto size=reader.size();
    if((format!="png"&&format!="jpeg"&&format!="jpg")||!size.isValid()||size.isEmpty()||
       qint64(size.width())*size.height()>40000000||reader.read().isNull())
        return fail(QStringLiteral("Chỉ hỗ trợ ảnh PNG/JPEG hợp lệ, tối đa 40 triệu pixel."));
    const QFileInfo dst(destination);
    if(dst.exists()||dst.isSymLink()||!destination.endsWith(QLatin1String(".pptx"),Qt::CaseInsensitive))
        return fail(QStringLiteral("Chọn tên PPTX đích mới."));
    QString error;const auto slides=slideEntries(source,&error);
    if(slide1<1||slide1>slides.size())return fail(QStringLiteral("Slide không tồn tại."));
    ft::ZipReader zip;QByteArray slide,rels,types;
    const auto entry=slides[slide1-1];const QFileInfo info(entry);
    const auto relEntry=info.path()+QStringLiteral("/_rels/")+info.fileName()+QStringLiteral(".rels");
    const QString typesEntry=QStringLiteral("[Content_Types].xml");
    if(info.path()!=QLatin1String("ppt/slides")||!zip.open(source,&error)||
       !read(zip,entry,&slide,&error)||!read(zip,relEntry,&rels,&error)||!read(zip,typesEntry,&types,&error))return fail(error);
    QSet<QString> ids;QXmlStreamReader rr(rels);
    while(!rr.atEnd()){
        rr.readNext();if(rr.isDTD())return fail(QStringLiteral("Không hỗ trợ DTD."));
        if(rr.isStartElement()&&rr.namespaceUri()==PR&&rr.name()==QLatin1String("Relationship")){
            const auto id=rr.attributes().value("Id").toString();
            if(id.isEmpty()||ids.contains(id))return fail(QStringLiteral("ID quan hệ trùng."));
            ids.insert(id);
        }
    }
    if(rr.hasError())return fail(QStringLiteral("Quan hệ slide lỗi."));
    QString relation,filename,media;
    const QString ext=format=="png"?QStringLiteral("png"):QStringLiteral("jpeg");
    for(int n=1;n<=100000;++n){
        const auto r=QStringLiteral("rIdDungPicture%1").arg(n);
        const auto f=QStringLiteral("dungPicture%1.%2").arg(n).arg(ext);
        const auto m=QStringLiteral("ppt/media/")+f;
        if(!ids.contains(r)&&!zip.find(m)){relation=r;filename=f;media=m;break;}
    }
    if(media.isEmpty())return fail(QStringLiteral("Không tạo được ID ảnh."));
    QByteArray patched;const auto result=patchNativePictureXml(slide,geometry,relation,&patched);if(!result.ok)return result;
    const QString ctNs=QStringLiteral("http://schemas.openxmlformats.org/package/2006/content-types");
    if(!appendPackageChild(&rels,PR,QStringLiteral("Relationships"),
        QStringLiteral("<Relationship xmlns=\"%1\" Id=\"%2\" Type=\"%3/image\" Target=\"../media/%4\"/>").arg(PR,relation,R,filename))||
       !appendPackageChild(&types,ctNs,QStringLiteral("Types"),
        QStringLiteral("<Override xmlns=\"%1\" PartName=\"/%2\" ContentType=\"image/%3\"/>").arg(ctNs,media,ext)))
        return fail(QStringLiteral("Không thêm được quan hệ ảnh."));
    QTemporaryDir temp(dst.absolutePath()+QStringLiteral("/.DungOffice-image-XXXXXX"));if(!temp.isValid())return fail(QStringLiteral("Không tạo được thư mục tạm."));
    const auto tmp=temp.filePath("image.pptx");
    const QHash<QString,QByteArray> changes{{entry,patched},{relEntry,rels},{typesEntry,types}};
    if(!dung::word::extendZipEntries(source,tmp,changes,{{media,image}},&error))return fail(error);
    ft::ZipReader check;
    if(slideEntries(tmp,&error)!=slides||!check.open(tmp,&error)||check.entries().size()!=zip.entries().size()+1)
        return fail(QStringLiteral("Không xác minh được gói ảnh mới."));
    for(const auto& old:zip.entries()){
        const auto* now=check.find(old.name);if(!now)return fail(QStringLiteral("Mất mục gốc."));
        if(changes.contains(old.name)){QByteArray data;if(!check.read(*now,&data,&error,32LL*1024*1024)||data!=changes.value(old.name))return fail(QStringLiteral("Mục ảnh không khớp."));}
        else if(now->crc!=old.crc||now->usize!=old.usize||now->csize!=old.csize||now->method!=old.method)return fail(QStringLiteral("Mục gốc bị thay đổi."));
    }
    QByteArray actual;if(!read(check,media,&actual,&error)||actual!=image)return fail(QStringLiteral("Dữ liệu ảnh không khớp."));
    if(!unchanged(source,fingerprint))return staleSource();
    if(!QFile::rename(tmp,destination))return fail(QStringLiteral("Không đặt được tên tệp đích."));
    return {true,{}};
}
Result patchNativeShapeXml(const QByteArray& xml,const NativeShapeOptions& o,QByteArray* output){
    static const QSet<QString> kinds{"text","rect","roundRect","ellipse","triangle","diamond"};
    static const QRegularExpression hex(QStringLiteral("^[0-9A-Fa-f]{6}$"));
    if(!output||!kinds.contains(o.kind)||!hex.match(o.fill).hasMatch()||!hex.match(o.ink).hasMatch()||
       o.x< -1000000000LL||o.x>1000000000LL||o.y< -1000000000LL||o.y>1000000000LL||
       o.w<=0||o.w>1000000000LL||o.h<=0||o.h>1000000000LL||o.fontSize<600||o.fontSize>9600||o.text.size()>16000||
       (o.kind=="text"&&o.text.trimmed().isEmpty()))
        return fail(QStringLiteral("Thông số hình hoặc chữ không hợp lệ."));
    const QString text=QString::fromUtf8(xml);
    qsizetype insert=-1;unsigned nextId=0;
    const auto point=nativeInsertionPoint(xml,&insert,&nextId);if(!point.ok)return point;
    QString fragment;QXmlStreamWriter w(&fragment);
    auto start=[&](const char* n){w.writeStartElement(QString::fromLatin1(n));};
    auto attr=[&](const char* n,const QString& v){w.writeAttribute(QString::fromLatin1(n),v);};
    auto color=[&](const QString& v){start("a:solidFill");start("a:srgbClr");attr("val",v.toUpper());w.writeEndElement();w.writeEndElement();};
    const bool textBox=o.kind=="text";
    start("p:sp");attr("xmlns:p",P);attr("xmlns:a","http://schemas.openxmlformats.org/drawingml/2006/main");
    start("p:nvSpPr");start("p:cNvPr");attr("id",QString::number(nextId));
    attr("name",QStringLiteral("DungObject %1").arg(nextId));w.writeEndElement();
    start("p:cNvSpPr");if(textBox)attr("txBox","1");w.writeEndElement();
    start("p:nvPr");w.writeEndElement();w.writeEndElement();
    start("p:spPr");start("a:xfrm");start("a:off");attr("x",QString::number(o.x));attr("y",QString::number(o.y));w.writeEndElement();
    start("a:ext");attr("cx",QString::number(o.w));attr("cy",QString::number(o.h));w.writeEndElement();w.writeEndElement();
    start("a:prstGeom");attr("prst",textBox?QStringLiteral("rect"):o.kind);start("a:avLst");w.writeEndElement();w.writeEndElement();
    if(textBox){start("a:noFill");w.writeEndElement();}else color(o.fill);
    start("a:ln");start("a:noFill");w.writeEndElement();w.writeEndElement();w.writeEndElement();
    start("p:txBody");start("a:bodyPr");attr("wrap","square");attr("anchor",textBox?"t":"ctr");
    start("a:normAutofit");w.writeEndElement();w.writeEndElement();start("a:lstStyle");w.writeEndElement();
    auto lines=o.text.split(QLatin1Char('\n'));
    for(auto line:lines){
        if(line.endsWith(QLatin1Char('\r')))line.chop(1);
        start("a:p");start("a:pPr");attr("algn",textBox?"l":"ctr");w.writeEndElement();
        start("a:r");start("a:rPr");attr("lang","vi-VN");attr("sz",QString::number(o.fontSize));color(o.ink);
        start("a:latin");attr("typeface","Arial");w.writeEndElement();w.writeEndElement();
        w.writeTextElement("a:t",line);w.writeEndElement();w.writeEndElement();
    }
    w.writeEndElement();w.writeEndElement();
    QString candidate=text;candidate.insert(insert,fragment);
    const auto bytes=candidate.toUtf8();
    QList<NativeGeometry> objects;
    if(w.hasError()||!nativeGeometry(bytes,&objects).ok)return fail(QStringLiteral("Không xác minh được hình mới."));
    bool found=false;for(const auto& g:objects)if(g.shapeId==nextId&&g.x==o.x&&g.y==o.y&&g.w==o.w&&g.h==o.h)found=true;
    if(!found)return fail(QStringLiteral("Hình mới không đúng kích thước."));
    *output=bytes;return {true,{}};
}
Result createNativeShapeCopy(const QString& source,const QString& destination,int slide1,const NativeShapeOptions& options,const QByteArray& expectedSource){
    return createPatchedCopy(source,destination,slide1,[&](const QByteArray& xml,QByteArray* out){return patchNativeShapeXml(xml,options,out);},expectedSource);
}
Result patchDiagramXml(const QByteArray& xml,qint64 width,qint64 height,const pptdiagram::Options& options,QByteArray* output){
    QList<pptdiagram::Node> nodes;
    if(!output||width<914400||height<914400||width>100000000||height>100000000||!pptdiagram::plan(options,&nodes))
        return fail(QStringLiteral("Nội dung hoặc kích thước sơ đồ không hợp lệ."));
    QString text=QString::fromUtf8(xml);
    if(text.toUtf8()!=xml)return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
    QXmlStreamReader xr(text);
    int depth=0,trees=0;qsizetype insertion=-1;unsigned maxId=0;
    bool validRoot=false,common=false;
    while(!xr.atEnd()){
        xr.readNext();
        if(xr.isDTD())return fail(QStringLiteral("XML có DTD."));
        if(xr.isStartElement()){
            ++depth;
            const auto n=xr.name().toString(),ns=xr.namespaceUri().toString();
            if(depth==1)validRoot=ns==P&&n=="sld";
            if(depth==2&&ns==P&&n=="cSld")common=true;
            if(depth==2&&n=="timing")return fail(QStringLiteral("Slide có Animation. Hãy chọn slide trống."));
            if(common&&depth==3&&ns==P&&n=="spTree")++trees;
            if(common&&trees==1&&depth==4&&(ns!=P||(n!="nvGrpSpPr"&&n!="grpSpPr")))
                return fail(QStringLiteral("Slide đã có nội dung. Hãy tạo slide trống trước."));
            if(ns==P&&n=="cNvPr"){
                bool ok=false;const auto id=xr.attributes().value("id").toUInt(&ok);
                if(!ok||id==0)return fail(QStringLiteral("ID hình không hợp lệ."));
                maxId=qMax(maxId,id);
            }
        }else if(xr.isEndElement()){
            if(common&&depth==3&&xr.namespaceUri()==P&&xr.name()==QLatin1String("spTree")){
                const auto off=xr.characterOffset();
                if(off>0&&off<=text.size())insertion=text.lastIndexOf(QLatin1Char('<'),off-1);
                if(insertion<0||!text.mid(insertion,2).startsWith("</"))return fail(QStringLiteral("Không xác minh vị trí sơ đồ."));
            }
            if(depth==2)common=false;
            --depth;
        }
    }
    if(xr.hasError()||!validRoot||trees!=1||insertion<0||maxId>1000000000u)
        return fail(QStringLiteral("Không đọc được slide trống."));
    // Write each shape as standalone XML, escaping all user text. No images.
    QString fragment;QXmlStreamWriter w(&fragment);
    const auto start=[&](const char* name){w.writeStartElement(QString::fromLatin1(name));};
    const auto attr=[&](const char* name,const QString& value){w.writeAttribute(QString::fromLatin1(name),value);};
    const auto color=[&](const QString& value){start("a:solidFill");start("a:srgbClr");attr("val",value);w.writeEndElement();w.writeEndElement();};
    const unsigned firstNodeId=maxId+1;
    const auto links=pptdiagram::edges(options,nodes);
    maxId+=unsigned(nodes.size());
    // Connectors are real attached DrawingML objects, drawn behind the boxes.
    for(const auto& edge:links){
        start("p:cxnSp");attr("xmlns:p",P);attr("xmlns:a","http://schemas.openxmlformats.org/drawingml/2006/main");
        start("p:nvCxnSpPr");start("p:cNvPr");attr("id",QString::number(++maxId));attr("name",QStringLiteral("Đường nối %1").arg(maxId));w.writeEndElement();
        start("p:cNvCxnSpPr");
        start("a:stCxn");attr("id",QString::number(firstNodeId+edge.from));attr("idx",QString::number(edge.startSite));w.writeEndElement();
        start("a:endCxn");attr("id",QString::number(firstNodeId+edge.to));attr("idx",QString::number(edge.endSite));w.writeEndElement();
        w.writeEndElement();start("p:nvPr");w.writeEndElement();w.writeEndElement();
        start("p:spPr");start("a:xfrm");
        if(edge.end.x()<edge.start.x())attr("flipH","1");
        if(edge.end.y()<edge.start.y())attr("flipV","1");
        start("a:off");attr("x",QString::number(qRound64(qMin(edge.start.x(),edge.end.x())*width)));attr("y",QString::number(qRound64(qMin(edge.start.y(),edge.end.y())*height)));w.writeEndElement();
        start("a:ext");attr("cx",QString::number(qRound64(qAbs(edge.end.x()-edge.start.x())*width)));attr("cy",QString::number(qRound64(qAbs(edge.end.y()-edge.start.y())*height)));w.writeEndElement();w.writeEndElement();
        start("a:prstGeom");attr("prst","line");start("a:avLst");w.writeEndElement();w.writeEndElement();
        start("a:ln");attr("w","25400");color("64748B");
        if(edge.arrow){start("a:tailEnd");attr("type","triangle");w.writeEndElement();}
        w.writeEndElement();w.writeEndElement();w.writeEndElement();
    }
    unsigned nodeId=firstNodeId;
    for(const auto& node:nodes){
        start("p:sp");attr("xmlns:p",P);attr("xmlns:a","http://schemas.openxmlformats.org/drawingml/2006/main");
        start("p:nvSpPr");start("p:cNvPr");attr("id",QString::number(nodeId++));attr("name",node.text.left(60));w.writeEndElement();
        start("p:cNvSpPr");w.writeEndElement();start("p:nvPr");w.writeEndElement();w.writeEndElement();
        start("p:spPr");start("a:xfrm");start("a:off");attr("x",QString::number(qRound64(node.rect.x()*width)));attr("y",QString::number(qRound64(node.rect.y()*height)));w.writeEndElement();
        start("a:ext");attr("cx",QString::number(qRound64(node.rect.width()*width)));attr("cy",QString::number(qRound64(node.rect.height()*height)));w.writeEndElement();w.writeEndElement();
        start("a:prstGeom");attr("prst","roundRect");start("a:avLst");w.writeEndElement();w.writeEndElement();color(node.fill);
        start("a:ln");start("a:noFill");w.writeEndElement();w.writeEndElement();w.writeEndElement();
        start("p:txBody");start("a:bodyPr");attr("wrap","square");attr("anchor","ctr");
        attr("lIns","45720");attr("rIns","45720");attr("tIns","22860");attr("bIns","22860");
        start("a:normAutofit");w.writeEndElement();w.writeEndElement();start("a:lstStyle");w.writeEndElement();
        start("a:p");start("a:pPr");attr("algn","ctr");w.writeEndElement();start("a:r");start("a:rPr");attr("lang","vi-VN");
        attr("sz",QString::number(qBound(1000,qRound((node.title?2400:1800)*height/6858000.0),3000)));
        attr("b",node.title?"1":"0");color(node.ink);start("a:latin");attr("typeface","Carlito");w.writeEndElement();w.writeEndElement();
        w.writeTextElement("a:t",node.text);w.writeEndElement();w.writeEndElement();w.writeEndElement();w.writeEndElement();
    }
    text.insert(insertion,fragment);
    QXmlStreamReader verify(text);int shapes=0,connectors=0;
    while(!verify.atEnd()){verify.readNext();if(verify.isStartElement()&&verify.namespaceUri()==P){
        if(verify.name()==QLatin1String("sp"))++shapes;else if(verify.name()==QLatin1String("cxnSp"))++connectors;
    }}
    if(verify.hasError()||shapes!=nodes.size()||connectors!=links.size())return fail(QStringLiteral("Không xác minh được sơ đồ đầu ra."));
    *output=text.toUtf8();return {true,{}};
}
Result createDiagramCopy(const QString& source,const QString& destination,int slide1,const pptdiagram::Options& options,const QByteArray& expectedSource){
    const auto expected=expectedSource.isEmpty()?sourceFingerprint(source):expectedSource;
    if(!unchanged(source,expected))return staleSource();
    ft::ZipReader z;QString error;QByteArray xml;
    if(!z.open(source,&error)||!read(z,"ppt/presentation.xml",&xml,&error))return fail(error);
    QXmlStreamReader xr(xml);qint64 width=0,height=0;int count=0;
    while(!xr.atEnd()){
        xr.readNext();if(xr.isDTD())return fail(QStringLiteral("XML có DTD."));
        if(xr.isStartElement()&&xr.namespaceUri()==P&&xr.name()==QLatin1String("sldSz")){
            ++count;width=xr.attributes().value("cx").toLongLong();height=xr.attributes().value("cy").toLongLong();
        }
    }
    if(xr.hasError()||count!=1)return fail(QStringLiteral("Không xác minh được kích thước slide."));
    return createPatchedCopy(source,destination,slide1,[&](const QByteArray& old,QByteArray* out){return patchDiagramXml(old,width,height,options,out);},expected);
}
Result createMasterBackgroundCopy(const QString& source,const QString& destination,const QString& entry,const QString& rgb,const QByteArray& expectedSource) {
    const auto expected=expectedSource.isEmpty()?sourceFingerprint(source):expectedSource;
    if(!unchanged(source,expected))return staleSource();
    QString error;
    const auto masters=masterEntries(source,&error);
    if (!masters.contains(entry)) return fail(error.isEmpty()?QStringLiteral("Master không tồn tại."):error);
    return createPatchedEntryCopy(source,destination,entry,[&](const QByteArray& xml,QByteArray* out){return patchMasterBackground(xml,rgb,out);},expected);
}
Result createCopy(const QString& source, const QString& destination, int slide1, const Options& options,const QByteArray& expectedSource) {
    if(options.effect==Effect::Morph&&slide1<2)return fail(QStringLiteral("Morph cần slide trước đó. Hãy chọn từ slide 2."));
    return createPatchedCopy(source, destination, slide1, [&](const QByteArray& xml, QByteArray* out) { return patchXml(xml, options, out); },expectedSource);
}
static Result createPatchedSlidesCopy(const QString& source,const QString& destination,const QList<int>& positions,
    const std::function<Result(int,const QByteArray&,QByteArray*)>& patch,const QByteArray& expectedSource){
    const auto expected=expectedSource.isEmpty()?sourceFingerprint(source):expectedSource;
    if(!unchanged(source,expected))return staleSource();
    const QFileInfo dst(destination),src(source);
    if(!source.endsWith(QLatin1String(".pptx"),Qt::CaseInsensitive)||!destination.endsWith(QLatin1String(".pptx"),Qt::CaseInsensitive)||
       dst.exists()||dst.isSymLink()||!QDir(dst.absolutePath()).exists()||!src.isFile())
        return fail(QStringLiteral("Chọn nguồn PPTX và tên PPTX mới chưa tồn tại."));
    QString error;const auto slides=slideEntries(source,&error);
    if(positions.isEmpty()||positions.size()>100)
        return fail(QStringLiteral("Chọn từ 1 đến 100 slide mỗi lần."));
    QSet<int> seen;
    for(int i:positions){
        if(i<1||i>slides.size()||seen.contains(i))
            return fail(error.isEmpty()?QStringLiteral("Slide không hợp lệ hoặc bị trùng."):error);
        seen.insert(i);
    }
    if(positions.size()==1)return createPatchedCopy(source,destination,positions.first(),
        [&](const QByteArray& xml,QByteArray* out){return patch(positions.first(),xml,out);},expected);
    // Single streaming ZIP pass, independent of number of patched slides.
    // Keep an explicit package size limit and bounded XML memory below.
    if(src.size()>512LL*1024*1024)
        return fail(QStringLiteral("Gói PPTX vượt giới hạn 512 MiB cho chỉnh sửa hàng loạt."));
    ft::ZipReader original;if(!original.open(source,&error))return fail(error);
    QHash<QString,QByteArray> patches;qint64 totalXml=0;
    for(int i:positions){
        QByteArray xml,patched;const auto entry=slides.at(i-1);
        if(!read(original,entry,&xml,&error))return fail(error);
        const auto result=patch(i,xml,&patched);
        if(!result.ok)return fail(QStringLiteral("Slide %1: ").arg(i)+result.error);
        totalXml+=patched.size();
        if(totalXml>64LL*1024*1024)return fail(QStringLiteral("Tổng XML slide quá lớn; hãy chia nhỏ khoảng."));
        patches.insert(entry,patched);
    }
    QTemporaryDir temp(QDir(dst.absolutePath()).filePath(QStringLiteral(".DungOffice-ppt-XXXXXX")));
    if(!temp.isValid())return fail(QStringLiteral("Không tạo được thư mục tạm."));
    const QString current=temp.filePath(QStringLiteral("patched.pptx"));
    if(patches.size()!=positions.size())return fail(QStringLiteral("Khoảng chọn có mục slide trùng lặp."));
    if(!dung::word::replaceZipEntries(source,current,patches,&error))return fail(error);
    {
        ft::ZipReader check;
        if(!check.open(current,&error)||check.entries().size()!=original.entries().size())
            return fail(QStringLiteral("Gói đầu ra không qua kiểm tra: ")+error);
        if(slideEntries(current,&error)!=slides)return fail(QStringLiteral("Thứ tự slide đầu ra thay đổi."));
        for(const auto& old:original.entries()){
            const auto* now=check.find(old.name);if(!now)return fail(QStringLiteral("Mất mục: ")+old.name);
            if(patches.contains(old.name)){
                QByteArray actual;
                if(!check.read(*now,&actual,&error,32LL*1024*1024)||actual!=patches.value(old.name))
                    return fail(QStringLiteral("Slide đầu ra không khớp: ")+old.name);
            }else if(old.crc!=now->crc||old.usize!=now->usize||old.csize!=now->csize||old.method!=now->method)
                return fail(QStringLiteral("Mục ngoài khoảng chọn bị thay đổi: ")+old.name);
        }
    }
    if(!unchanged(source,expected))return staleSource();
    if(!QFile::rename(current,destination))return fail(QStringLiteral("Không đặt được tên đích; không ghi đè."));
    return {true,{}};
}
static Result createPatchedRangeCopy(const QString& source,const QString& destination,int first,int last,
    const std::function<Result(const QByteArray&,QByteArray*)>& patch,const QByteArray& expectedSource){
    if(first<1||last<first||qint64(last)-first>=100)return fail(QStringLiteral("Khoảng slide không hợp lệ."));
    QList<int> positions;
    for(qint64 i=first;i<=last;++i)positions.append(int(i));
    return createPatchedSlidesCopy(source,destination,positions,
        [&](int,const QByteArray& xml,QByteArray* out){return patch(xml,out);},expectedSource);
}
Result createNativeAutomaticTimingDeckCopy(const QString& source,const QString& destination,const QMap<int,QList<NativeTimingEdit>>& edits,const QByteArray& expectedSource){
    return createPatchedSlidesCopy(source,destination,edits.keys(),
        [&](int slide,const QByteArray& xml,QByteArray* out){return patchNativeAutomaticTimingBatch(xml,edits.value(slide),out);},expectedSource);
}
Result patchMorphObjectName(const QByteArray& xml,const NativeGeometry& expected,const QString& name,QByteArray* output){
    if(!output||!name.startsWith(QLatin1String("!!"))||name.size()<3||name.size()>128)
        return fail(QStringLiteral("Tên ghép Morph không hợp lệ."));
    QList<NativeGeometry> objects;
    const auto scan=nativeGeometry(xml,&objects);if(!scan.ok)return scan;
    bool found=false;
    for(const auto& object:objects)if(sameGeometry(object,expected))found=true;
    if(!found)return fail(QStringLiteral("Đối tượng ghép đã thay đổi; chọn lại."));
    if(expected.name.startsWith(QLatin1String("!!"))&&expected.name!=name)
        return fail(QStringLiteral("Đối tượng đã có tên ghép Morph khác; không tự ghi đè."));
    const auto text=QString::fromUtf8(xml);
    QXmlStreamReader r(text);
    qsizetype start=-1,length=0;int matchingId=0,matchingName=0;
    while(!r.atEnd()){
        r.readNext();if(r.isDTD())return fail(QStringLiteral("Không hỗ trợ DTD."));
        if(!r.isStartElement()||r.namespaceUri()!=P||r.name()!=QLatin1String("cNvPr"))continue;
        const auto attrs=r.attributes();bool ok=false;
        const auto id=attrs.value(QLatin1String("id")).toUInt(&ok);
        const auto oldName=attrs.value(QLatin1String("name")).toString();
        if(oldName==name)++matchingName;
        if(!ok||id!=expected.shapeId)continue;
        if(++matchingId!=1||oldName!=expected.name)return fail(QStringLiteral("ID hoặc tên đối tượng không duy nhất."));
        const auto end=r.characterOffset();
        const auto begin=end>0&&end<=text.size()?text.lastIndexOf(QLatin1Char('<'),end-1):-1;
        if(begin<0)return fail(QStringLiteral("Không xác minh được thẻ tên đối tượng."));
        // Tokenize complete attribute values, rather than matching the word
        // name inside another attribute's quoted content.
        const auto tag=text.mid(begin,end-begin);
        const QRegularExpression attr(QStringLiteral("\\s+([A-Za-z_:][A-Za-z0-9_.:-]*)\\s*=\\s*([\"'])(.*?)\\2"),QRegularExpression::DotMatchesEverythingOption);
        auto it=attr.globalMatch(tag);
        while(it.hasNext()){
            const auto m=it.next();if(m.captured(1)!=QLatin1String("name"))continue;
            if(start>=0)return fail(QStringLiteral("Tên XML bị trùng."));
            start=begin+m.capturedStart(3);length=m.capturedLength(3);
        }
    }
    if(r.hasError()||matchingId!=1||start<0||matchingName>(expected.name==name?1:0))
        return fail(QStringLiteral("Tên ghép Morph đã được dùng hoặc không xác minh được đối tượng."));
    if(expected.name==name){*output=xml;return {true,{}};}
    QString patched=text;patched.replace(start,length,name.toHtmlEscaped().replace(QLatin1Char('\''),QStringLiteral("&apos;")));
    const auto bytes=patched.toUtf8();
    QList<NativeGeometry> after;
    const auto verify=nativeGeometry(bytes,&after);
    if(!verify.ok||after.size()!=objects.size())return fail(QStringLiteral("Không xác minh được tên Morph sau sửa."));
    for(int i=0;i<objects.size();++i){
        auto wanted=objects[i];if(wanted.shapeId==expected.shapeId)wanted.name=name;
        if(!sameGeometry(wanted,after[i]))return fail(QStringLiteral("Đối tượng ngoài vùng ghép bị thay đổi."));
    }
    *output=bytes;return {true,{}};
}
Result createMorphPairCopy(const QString& source,const QString& destination,int firstSlide1,const NativeGeometry& from,const NativeGeometry& to,const Options& options,const QByteArray& expectedSource){
    if(firstSlide1<1||firstSlide1>=100000||from.kind!=to.kind||options.effect!=Effect::Morph)
        return fail(QStringLiteral("Chọn hai đối tượng cùng loại ở hai slide liên tiếp."));
    const bool namedFrom=from.name.startsWith(QLatin1String("!!")),namedTo=to.name.startsWith(QLatin1String("!!"));
    if(namedFrom&&namedTo&&from.name!=to.name)return fail(QStringLiteral("Hai đối tượng đã thuộc hai cặp Morph khác nhau."));
    const QString name=namedFrom?from.name:namedTo?to.name:QStringLiteral("!!DungMorph-%1-%2-%3").arg(firstSlide1).arg(from.shapeId).arg(to.shapeId);
    int index=0;
    return createPatchedRangeCopy(source,destination,firstSlide1,firstSlide1+1,[&](const QByteArray& xml,QByteArray* out){
        const bool first=index++==0;
        QByteArray named;
        const auto rename=patchMorphObjectName(xml,first?from:to,name,&named);
        if(!rename.ok)return rename;
        if(first){*out=named;return Result{true,{}};}
        return patchXml(named,options,out);
    },expectedSource);
}
Result createRangeCopy(const QString& source,const QString& destination,int first,int last,const Options& options,const QByteArray& expectedSource){
    if(options.effect==Effect::Morph&&first<2)return fail(QStringLiteral("Morph cần slide trước đó. Hãy chọn từ slide 2."));
    return createPatchedRangeCopy(source,destination,first,last,[&](const QByteArray& xml,QByteArray* out){return patchXml(xml,options,out);},expectedSource);
}
Result createClearAnimationRangeCopy(const QString& source,const QString& destination,int first,int last,const QByteArray& expectedSource){
    // An already static slide in a batch is safe to keep byte-for-byte;
    // malformed or ambiguous timing still aborts the entire transaction.
    return createPatchedRangeCopy(source,destination,first,last,[](const QByteArray& xml,QByteArray* out){
        const QString text=QString::fromUtf8(xml);
        if(text.toUtf8()!=xml)return fail(QStringLiteral("Chỉ hỗ trợ XML UTF-8."));
        const auto scan=scanAnimation(text);
        if(!scan.error.isEmpty())return fail(scan.error);
        if(!scan.hasTiming){*out=xml;return Result{true,{}};}
        return clearAnimationXml(xml,out);
    },expectedSource);
}
Result createClearAnimationCopy(const QString& source,const QString& destination,int slide1,const QByteArray& expectedSource){
    return createPatchedCopy(source,destination,slide1,[](const QByteArray& xml,QByteArray* out){return clearAnimationXml(xml,out);},expectedSource);
}
Result createAnimationCopy(const QString& source, const QString& destination, int slide1, const AnimationOptions& options,const QByteArray& expectedSource) {
    return createAnimationSequenceCopy(source, destination, slide1, {options},expectedSource);
}
Result createReplaceAnimationSequenceCopy(const QString& source,const QString& destination,int slide1,const QList<AnimationOptions>& effects,const QByteArray& expectedSource){
    return createPatchedCopy(source,destination,slide1,[&](const QByteArray& xml,QByteArray* out){return replaceAnimationSequenceXml(xml,effects,out);},expectedSource);
}
Result createAnimationSequenceCopy(const QString& source, const QString& destination, int slide1, const QList<AnimationOptions>& effects,const QByteArray& expectedSource) {
    return createPatchedCopy(source, destination, slide1, [&](const QByteArray& xml, QByteArray* out) { return patchAnimationSequenceXml(xml, effects, out); },expectedSource);
}
}
