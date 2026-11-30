// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "dung/Engine.h"
#include "MorphPackage.h"
#include "MorphRenderer.h"
#include "SimpleEntrance.h"
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QPainter>
namespace slideshow {
inline QJsonObject morphSlideInfo(dung::Document& doc,int part){
    const auto info=QJsonDocument::fromJson(QByteArray::fromStdString(doc.presentationInfo())).object();
    for(const auto& value:info.value("slides").toArray()){
        const auto slide=value.toObject();if(slide.value("index").toInt(-1)==part)return slide;
    }
    return {};
}
inline QJsonObject morphLayerInfo(const dung::Document::SlideLayer& layer){
    return QJsonDocument::fromJson(QByteArray::fromStdString(layer.json)).object();
}
inline QImage morphLayerImage(const dung::Document::SlideLayers& layers,const dung::Document::SlideLayer& layer){
    if(layers.width<=0||layers.height<=0||layer.pixels.size()!=size_t(layers.width)*layers.height*4)return {};
    return QImage(layer.pixels.data(),layers.width,layers.height,layers.width*4,
                  layers.rgba?QImage::Format_RGBA8888_Premultiplied:QImage::Format_ARGB32_Premultiplied);
}
inline QRect morphAlphaBounds(const QImage& image){
    int l=image.width(),r=-1,t=image.height(),b=-1;
    // Native layer buffers are four-byte premultiplied pixels. Only the
    // first and last occupied pixel of a row can change its bounding box.
    // This avoids visiting the entire interior of a large opaque picture.
    if(image.depth()!=32||image.isNull())return {};
    for(int y=0;y<image.height();++y){
        const auto* pixels=image.constScanLine(y);
        int first=0;
        while(first<image.width()&&!pixels[first*4+3])++first;
        if(first==image.width())continue;
        int last=image.width()-1;
        while(last>first&&!pixels[last*4+3])--last;
        l=qMin(l,first);r=qMax(r,last);t=qMin(t,y);b=y;
    }
    return r<l?QRect():QRect(QPoint(l,t),QPoint(r,b));
}
inline bool morphOriginalFrames(dung::Document& doc,int part,int width,int height,MorphScene* scene,const QString& knownHash={}){
    if(!scene)return false;
    const auto hash=knownHash.isEmpty()?morphSlideInfo(doc,part).value("hash").toString():knownHash;
    dung::Document::SlideLayers layers;
    if(hash.isEmpty()||!doc.renderSlideLayers(part,hash.toStdString(),width,height,layers))return false;
    QImage background(layers.width,layers.height,QImage::Format_ARGB32_Premultiplied);
    if(background.isNull())return false;
    background.fill(Qt::white);
    QImage initial=background.copy(),final=background.copy();
    if(initial.isNull()||final.isNull())return false;
    QHash<QString,const dung::Document::SlideLayer*> fields;
    QSet<QString> used;
    for(const auto& layer:layers.layers){
        const auto info=morphLayerInfo(layer);
        if(info.value("slideHash").toString()!=hash)return false;
        if(info.value("group").toString()!="TextFields")continue;
        const auto id=info.value("content").toObject().value("hash").toString();
        if(id.isEmpty()||fields.contains(id)||morphLayerImage(layers,layer).isNull())return false;
        fields.insert(id,&layer);
    }
    QPainter painter(&background),first(&initial),last(&final);bool gotBackground=false;
    auto drawBase=[&](const QImage& image){
        painter.drawImage(0,0,image);first.drawImage(0,0,image);last.drawImage(0,0,image);
    };
    for(const auto& layer:layers.layers){
        const auto info=morphLayerInfo(layer);
        const auto group=info.value("group").toString(),type=info.value("type").toString();
        if(group=="TextFields")continue;
        if(group=="DrawPage"){
            const auto image=morphLayerImage(layers,layer);
            if(image.isNull())return false;
            if(type=="bitmap"){first.drawImage(0,0,image);last.drawImage(0,0,image);}
            else if(type=="animated"){
                const auto visible=info.value("content").toObject().value("initVisible");
                if(!visible.isBool())return false;
                if(visible.toBool())first.drawImage(0,0,image);
                last.drawImage(0,0,image);
            }else return false;
            continue;
        }
        if(group!="Background"&&group!="MasterPage")return false;
        if(group=="MasterPage"&&type=="placeholder"){
            const auto content=info.value("content").toObject();
            const auto id=content.value("hash").toString(),kind=content.value("type").toString();
            if(id.isEmpty()||used.contains(id))return false;
            used.insert(id);
            const auto* field=fields.value(id,nullptr);
            if(field){
                if(morphLayerInfo(*field).value("content").toObject().value("type").toString()!=kind)return false;
                drawBase(morphLayerImage(layers,*field));
            }else if(kind!="DateTime"&&kind!="Footer"&&kind!="SlideNumber")return false;
            continue;
        }
        if(type!="bitmap")return false;
        const auto image=morphLayerImage(layers,layer);
        if(image.isNull())return false;
        if(group=="Background")gotBackground=true;
        drawBase(image);
    }
    painter.end();first.end();last.end();
    for(auto it=fields.cbegin();it!=fields.cend();++it)if(!used.contains(it.key()))return false;
    if(!gotBackground)return false;
    scene->background=std::move(background);
    scene->nativeInitial=std::move(initial);scene->nativeFinal=std::move(final);return true;
}
inline bool loadMorphScene(dung::Document& doc,const QString& source,const QString& entry,int part,
                           const QSizeF& page,const QVector<MorphObject>& objects,bool initial,
                           int width,int height,MorphScene* result,QString* error,const QString& knownHash={},bool allowCompact=true,bool allowBatches=true,const MorphScene* originalFrames=nullptr){
    if(!result||!doc.importSnapshotCurrent()||objects.isEmpty()||width<1||height<1)return false;
    MorphScene scene;scene.pageEmu=page;scene.objects=objects;
    // Scratch retries change only the disposable isolation package. The
    // immutable original reference images are independent of that package;
    // reuse their shared pixels rather than render the original again.
    if(originalFrames){
        scene.background=originalFrames->background;
        scene.nativeInitial=originalFrames->nativeInitial;
        scene.nativeFinal=originalFrames->nativeFinal;
    }else if(!morphOriginalFrames(doc,part,width,height,&scene,knownHash)){
        if(error)*error=QStringLiteral("Không lấy được nền slide gốc.");
        return false;
    }
    // A single oversized off-slide image must not force every small label
    // and connector to render at a fraction of its native resolution.
    QSet<unsigned> regular,oversized;
    QHash<unsigned,int> objectIndex;
    for(int i=0;i<objects.size();++i){
        const auto& o=objects[i];objectIndex.insert(o.shapeId,i);
        if(o.bounds.width()>page.width()*1.5||o.bounds.height()>page.height()*1.5)oversized.insert(o.shapeId);
        else regular.insert(o.shapeId);
    }
    QVector<QSet<unsigned>> batches;
    if(allowBatches&&!regular.isEmpty()&&!oversized.isEmpty())batches={regular,oversized};
    else batches.append(QSet<unsigned>{});
    scene.sprites.resize(objects.size());scene.visible.resize(objects.size());
    bool anyCompact=false;bool success=true;qint64 bytes=0;
    QString stage=QStringLiteral("Tạo PPTX tạm");
    for(const auto& batch:batches){
    QTemporaryDir temp;
    QString scratchFile;MorphScratch scratch;bool compact=false;
    if(!createMorphScratchCopy(source,entry,part,page,objects,temp,&scratchFile,&scratch,error,allowCompact,&compact,batch)){
        success=false;break;
    }
    anyCompact=anyCompact||compact;
    for(int i=0;i<scratch.shapeIds.size();++i){
        const int index=objectIndex.value(scratch.shapeIds[i],-1);
        if(index<0)return false;
        scene.visible[index]=scratch.initiallyVisible[i];
    }
    stage=QStringLiteral("Mở PPTX tạm bằng engine");
    const auto batchOk=doc.withScratchPresentation(dung::fromUtf8(scratchFile.toUtf8().toStdString()),[&](dung::Document& copy){
        // Only the selected slide is listed in the scratch presentation;
        // the engine need not import all other slides or their animation trees.
        // Preserve source slide identity through the original relationships.
        stage=QStringLiteral("Số slide trong bản tạm không hợp lệ");
        if(copy.partCount()!=1)return false;
        constexpr int scratchPart=0;
        const auto metadata=morphSlideInfo(copy,scratchPart);
        const auto hash=metadata.value("hash").toString();
        stage=QStringLiteral("Engine không trả đủ target Animation tạm (%1 đối tượng)").arg(scratch.shapeIds.size());
        QVector<ClickEntrance> targets;
        if(hash.isEmpty()||!findEntrancePlans(metadata.value("animations").toObject().value("root").toObject(),&targets,32)||
           targets.size()!=scratch.shapeIds.size())return false;
        // The scratch main sequence is generated in original shape order.
        // Native effect target hashes identify isolated bitmaps unambiguously.
        QHash<QString,int> targetIndex;
        for(int i=0;i<targets.size();++i){
            if(targets[i].target.isEmpty()||targetIndex.contains(targets[i].target)||targets[i].plan.kind!=TransitionKind::Cut)return false;
            targetIndex.insert(targets[i].target,i);
        }
        const double scale=qMin(1280.0/scratch.canvasEmu.width(),1280.0/scratch.canvasEmu.height());
        const int sw=qBound(1,qRound(scratch.canvasEmu.width()*scale),1280);
        const int sh=qBound(1,qRound(scratch.canvasEmu.height()*scale),1280);
        stage=QStringLiteral("Render lớp đối tượng tạm");
        dung::Document::SlideLayers layers;
        if(!copy.renderSlideLayers(scratchPart,hash.toStdString(),sw,sh,layers))return false;
        QSet<int> seen;
        for(const auto& layer:layers.layers){
            stage=QStringLiteral("Lớp tạm không hợp lệ (đã đọc %1/%2)").arg(seen.size()).arg(scratch.shapeIds.size());
            const auto info=morphLayerInfo(layer);
            if(info.value("slideHash").toString()!=hash)return false;
            const auto group=info.value("group").toString(),type=info.value("type").toString();
            if(group!="DrawPage")continue;
            if(type!="animated")return false;
            const auto content=info.value("content").toObject();
            const int i=targetIndex.value(content.value("hash").toString(),-1);
            if(i<0||seen.contains(i)||!content.value("initVisible").isBool()||content.value("initVisible").toBool())return false;
            seen.insert(i);
            const int index=objectIndex.value(scratch.shapeIds[i],-1);
            if(index<0)return false;
            const auto image=morphLayerImage(layers,layer);
            if(image.isNull())return false;
            const auto pixels=morphAlphaBounds(image);
            if(pixels.isEmpty()){
                // A deliberately empty shape is safe to keep transparent.
                QImage empty(1,1,QImage::Format_ARGB32_Premultiplied);empty.fill(Qt::transparent);
                scene.sprites[index]={empty,QRectF(0,0,1,1)};continue;
            }
            // Reject clipped scratch sprites instead of losing off-slide content.
            if(pixels.left()==0||pixels.top()==0||pixels.right()==image.width()-1||pixels.bottom()==image.height()-1){
                stage=QStringLiteral("Đối tượng %1 bị cắt ở biên canvas tạm").arg(scratch.shapeIds[i]);return false;
            }
            const auto b=scratch.centered[i];
            const qreal ex=scratch.canvasEmu.width()/layers.width,ey=scratch.canvasEmu.height()/layers.height;
            const QRectF local((pixels.x()*ex-b.x())/b.width(),(pixels.y()*ey-b.y())/b.height(),
                               pixels.width()*ex/b.width(),pixels.height()*ey/b.height());
            bytes+=qint64(pixels.width())*pixels.height()*4;
            if(bytes>64LL*1024*1024){stage=QStringLiteral("Vượt bộ nhớ bitmap Morph 64 MiB");return false;}
            scene.sprites[index]={image.copy(pixels),local};
        }
        stage=QStringLiteral("Thiếu lớp tạm (%1/%2)").arg(seen.size()).arg(scratch.shapeIds.size());
        return seen.size()==scratch.shapeIds.size();
    });
    if(!batchOk){success=false;break;}
    }
    if(!success||!scene.valid()){
        if(batches.size()>1)return loadMorphScene(doc,source,entry,part,page,objects,initial,width,height,result,error,knownHash,allowCompact,false,&scene);
        if(anyCompact)return loadMorphScene(doc,source,entry,part,page,objects,initial,width,height,result,error,knownHash,false,false,&scene);
        if(error)*error=QStringLiteral("Không dựng được Morph: %1").arg(stage);
        return false;
    }
    // Compare isolated sprites with the independent original slide layers.
    // This also detects misordered scratch shape targets or lost text styling.
    if(!morphFrameMatches(composeMorphScene(scene,true),scene.nativeInitial)||
       !morphFrameMatches(composeMorphScene(scene,false),scene.nativeFinal)){
        if(batches.size()>1)return loadMorphScene(doc,source,entry,part,page,objects,initial,width,height,result,error,knownHash,allowCompact,false,&scene);
        if(anyCompact)return loadMorphScene(doc,source,entry,part,page,objects,initial,width,height,result,error,knownHash,false,false,&scene);
        if(error)*error=QStringLiteral("Bitmap đối tượng không khớp hình ảnh của slide gốc.");
        return false;
    }
    if(!initial)for(int i=0;i<objects.size();++i)scene.visible[i]=!objects[i].hidden;
    *result=std::move(scene);return true;
}
}
