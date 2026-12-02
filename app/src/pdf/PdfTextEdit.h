// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "PdfOps.h"
#include <QPointF>
#include <QRectF>
#include <QVector>
#include <QImage>
#include <QColor>
#include <optional>
#include <memory>
namespace pdfedit {
bool available();
// Shared input constraint for native text objects; font coverage is still
// verified separately by PDFium when applying a change.
inline bool editableText(const QString& text){
    if(text.isEmpty()||text.size()>500)return false;
    for(const QChar c:text){
        if(c==QLatin1Char(' '))continue;
        if(!c.isPrint()||c.isSpace()||c.isSurrogate()||
           c.category()==QChar::Other_PrivateUse||c.category()==QChar::Other_NotAssigned)return false;
    }
    return true;
}
// Bounded, value-only model: no PDFium handle crosses the library mutex.
// Bounds use the same normalized top-left coordinates as the page canvas.
struct TextObject {QString text; QRectF bounds;};
struct TextInventory {QVector<TextObject> objects;QString error;};
TextInventory inspectTextObjects(const QString& source,int page,const QByteArray& expectedSource);
struct ImageSelection {QRectF bounds;QString error;};
ImageSelection inspectImageAt(const QString& source,int page,QPointF point,const QByteArray& expectedSource);
// Normalized page geometry; scale both axes together, and keep within page.
inline QRectF imageGestureBounds(QRectF original,QPointF delta,bool resize){
    if(original.isEmpty()||!QRectF(0,0,1,1).contains(original))return {};
    if(!resize){
        original.moveLeft(qBound(0.,original.left()+delta.x(),1.-original.width()));
        original.moveTop(qBound(0.,original.top()+delta.y(),1.-original.height()));
        return original;
    }
    const double scaleMax=qMin((1.-original.left())/original.width(),(1.-original.top())/original.height());
    const double minScale=.05/original.width();
    if(scaleMax<minScale)return original;
    const double scale=qBound(minScale,1.+delta.x()/original.width(),scaleMax);
    return QRectF(original.topLeft(),original.size()*scale);
}

inline int hitTextObject(const QVector<TextObject>& objects,QPointF point){
    int hit=-1;
    for(int i=0;i<objects.size();++i)if(objects[i].bounds.contains(point)){
        if(hit>=0)return -1;
        hit=i;
    }
    return hit;
}

// Native image object on the current page. Center is normalized from top-left;
// widthPercent is a percentage of page width, aspect ratio is preserved.
dungpdf::Result insertImage(const QString& source,int page,const QString& imagePath,QPointF center,
                           double widthPercent,const QByteArray& expectedSource,const QString& dest);
// Select one unambiguous top-level image by a point, then move/resize it.
// widthPercent=0 retains the existing size.
dungpdf::Result moveImage(const QString& source,int page,QPointF selected,QPointF center,
                          double widthPercent,const QByteArray& expectedSource,const QString& dest);
// Replace one selected image with a new independent image object, fitting
// the old bounding box without distorting aspect ratio.
dungpdf::Result replaceImage(const QString& source,int page,QPointF selected,const QString& imagePath,
                             const QByteArray& expectedSource,const QString& dest);
// Remove one unambiguous top-level image, retaining the other page objects.
dungpdf::Result removeImage(const QString& source,int page,QPointF selected,
                            const QByteArray& expectedSource,const QString& dest);
// A batch is relative to one immutable source revision, not to successive
// exports. All targets are resolved before modifying their page.
struct TextChange {
    int page=0;
    QString oldText,newText;
    std::optional<QPointF> selected;
    QColor fillColor; // invalid: preserve original PDF fill color
    double scale=1.0; // uniform size relative to original text transform, baseline retained
};
// Conservative multiline block: one independent native text object per line.
// Fragmented lines, overlapping columns and ambiguous neighbours are not merged.
QVector<int> textBlockAt(const QVector<TextObject>& objects,int anchor);
bool planTextBlock(int page,const QVector<TextObject>& objects,const QVector<int>& lines,
                   const QString& replacement,QVector<TextChange>* changes,QString* error=nullptr);
struct ImageChange {int page=0;QPointF selected;QRectF bounds;};
struct ObjectChanges {
    QVector<TextChange> text;
    QVector<ImageChange> images;
    struct ImageDeletion {int page=0;QPointF selected;};
    QVector<ImageDeletion> deletedImages;
    // The pixels are owned by the journal (Qt implicit sharing), not a
    // file path which might disappear or change before final export.
    struct ImageAsset {
        int page=0;
        std::optional<QPointF> selected;
        QPointF center;
        double widthPercent=30;
        QImage pixels;
        QRectF overrideBounds; // optional explicit normalized transform after a gesture
    };
    QVector<ImageAsset> assets;
    bool isEmpty()const{return size()==0;}
    qsizetype size()const{return text.size()+images.size()+deletedImages.size()+assets.size();}
    qint64 assetBytes()const{qint64 n=0;for(const auto& asset:assets)n+=asset.pixels.sizeInBytes();return n;}
};
QImage loadImagePixels(const QString& path,QString* error=nullptr);
dungpdf::Result replacePageObjects(const QString& source,const ObjectChanges& changes,
                                  const QString& dest,const QByteArray& expectedSource);
dungpdf::Result replaceObjects(const QString& source,const QVector<TextChange>& changes,
                               const QString& dest,const QByteArray& expectedSource);
// Render an actual PDFium page with staged object changes, without writing
// a PDF file. The original source is never modified.
struct TextPreview {QImage image;QString error;};
// Verified immutable PDF bytes for one private editor revision. Preview
// never writes to disk; final export independently rechecks the source SHA.
class PreviewSource {
public:
    bool load(const QString& source,const QByteArray& expectedSource,QString* error=nullptr);
    bool matches(const QString& source,const QByteArray& expectedSource)const;
    TextPreview render(const ObjectChanges& changes,int page,QSize pixels)const;
    // Render a subrectangle at the same scale and origin as the full page.
    // Caller must composite only into a raster of the same source/scale.
    TextPreview renderRegion(const ObjectChanges& changes,int page,QSize pixels,QRect region)const;
    // Read-only parsed PDFium document, reused for native object hit tests.
    struct DraftStats {quint64 builds=0,hits=0,updates=0;};
    DraftStats draftStats()const;
    // Return native before/after bounds only when the retained draft matches
    // the supplied journal exactly. Empty means render the full page.
    QRectF textBounds(const ObjectChanges& journal,int page,const TextChange& target)const;
    // One result per journal text entry; other pages or unverified targets stay empty.
    QVector<QRectF> textBoundsForPage(const ObjectChanges& journal,int page)const;
    QRectF assetBounds(const ObjectChanges::ImageAsset& asset)const;
    TextInventory inspectText(int page)const;
    ImageSelection inspectImage(int page,QPointF point)const;
    void clear(){m_native.reset();m_bytes.clear();m_path.clear();m_identity.clear();}
private:
    QVector<QRectF> collectTextBounds(const ObjectChanges& journal,int page,int onlyIndex)const;
    struct NativeReadState;
    std::shared_ptr<NativeReadState> m_native;
    QByteArray m_bytes,m_identity;
    QString m_path;
};
TextPreview previewPageObjects(const QString& source,const ObjectChanges& changes,
                               int page,QSize pixels,const QByteArray& expectedSource);
TextPreview previewTextChanges(const QString& source,const QVector<TextChange>& changes,
                               int page,QSize pixels,const QByteArray& expectedSource);
dungpdf::Result replaceObject(const QString& source,int page,const QString& oldText,const QString& newText,const QString& dest,
                             const QByteArray& expectedSource = {}, std::optional<QPointF> selected = std::nullopt);
}
