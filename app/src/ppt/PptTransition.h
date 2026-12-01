// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QList>
#include <QMap>
#include <cmath>
#include "QuickDiagram.h"
namespace ppttransition {
enum class Effect { None, Fade, PushLeft, WipeLeft, Dissolve, PushRight, PushUp, PushDown, WipeRight, WipeUp, WipeDown, Morph, CoverLeft, CoverRight, CoverUp, CoverDown, PullLeft, PullRight, PullUp, PullDown, CoverLeftUp, CoverRightUp, CoverLeftDown, CoverRightDown, PullLeftUp, PullRightUp, PullLeftDown, PullRightDown, SplitHorizontalOut, SplitHorizontalIn, SplitVerticalOut, SplitVerticalIn, BlindsHorizontal, BlindsVertical, CheckerHorizontal, CheckerVertical, Circle, Diamond, Wheel1, Wheel2, Wheel3, Wheel4, Wheel8 };
struct Options { Effect effect = Effect::Fade; int speed = 1; bool onClick = true; int autoAdvanceMs = 0; int morphDurationMs = 2000; bool preserveMorphAdvance = true; };
struct Result { bool ok = false; QString error; };
// Full content identity; empty means unreadable, never a valid fingerprint.
QByteArray sourceFingerprint(const QString& source);
// Slide order is from presentation.xml and its relationships, NOT slide file names.
QStringList slideEntries(const QString& source, QString* error);
// Editor part count is required for a re-export, not for read-only playback
// of original OOXML bytes. Ambiguous current-slide mappings require consent
// to restart at slide one; never clamp to an arbitrary different slide.
enum class PlaybackHandoff { Refuse, Ready, ConfirmFromStart };
inline PlaybackHandoff playbackHandoff(int count,int engineCount,int start,int transitionTarget,
                                       bool immutableOriginal,bool originalOnly){
    if(count<=0||(!immutableOriginal&&!originalOnly&&count!=engineCount))
        return PlaybackHandoff::Refuse;
    if(start<0||start>=count||transitionTarget>=count||transitionTarget< -1||
       ((originalOnly||count!=engineCount)&&(start!=0||transitionTarget>=0)))
        return PlaybackHandoff::ConfirmFromStart;
    return PlaybackHandoff::Ready;
}

// Duplicate a simple slide without an engine roundtrip; original notes stay
// attached to the original slide. Unsupported dependent parts are rejected.
Result createDuplicateSlideCopy(const QString& source,const QString& destination,int slide1,const QByteArray& expectedSource={});
Result patchXml(const QByteArray& xml, const Options& options, QByteArray* output);
Result createCopy(const QString& source, const QString& destination, int slide1, const Options& options, const QByteArray& expectedSource = {});
// Inclusive 1-based slide range, resolved using presentation relationships.
Result createRangeCopy(const QString& source,const QString& destination,int first,int last,const Options& options, const QByteArray& expectedSource = {});
struct Shape { unsigned id = 0; QString name; };
// Individual text runs in editable shapes, including nested group children. Preserve formatting,
// object identity and every byte outside the selected a:t contents.
struct NativeTextRun { unsigned shapeId=0; QString shapeName; QString text; };
struct NativeTextStyle {int size=-1,bold=-1,italic=-1;}; // size in 1/100 pt; -1 unchanged/inherited
Result nativeTextStyles(const QByteArray& xml,QList<NativeTextStyle>* styles);
Result patchNativeTextStyle(const QByteArray& xml,int index,const NativeTextRun& expected,const NativeTextStyle& changes,QByteArray* output);
Result createNativeTextStyleCopy(const QString& source,const QString& destination,int slide1,int index,const NativeTextRun& expected,const NativeTextStyle& changes,const QByteArray& expectedSource={});
// Direct geometry edits of top-level shapes, pictures and whole groups in EMU.
// Individual group-child geometry, placeholders without explicit transforms and connectors
// are not edited by this path.
struct NativeGeometry { unsigned shapeId=0; QString name; QString kind; qint64 x=0,y=0,w=0,h=0; qint64 rotation=0; }; // rotation in 1/60000 degree
// A selection rectangle is only a suggestion, not an object identifier.
// LOK coordinates are twips, 635 EMU per twip. Never guess between overlaps.
inline int suggestNativeGeometry(const QList<NativeGeometry>& objects,qint64 x,qint64 y,qint64 w,qint64 h,bool allowRotated=false){
    if(w<=0||h<=0||w>1000000||h>1000000||x< -1000000||x>1000000||y< -1000000||y>1000000)return -1;
    int found=-1;
    constexpr qint64 tolerance=3*635;
    for(int k=0;k<objects.size();++k){
        const auto& g=objects[k];
        const bool rotated=g.rotation%21600000!=0;
        const auto matches=[&](double bx,double by,double bw,double bh){
            return std::abs(bx-x*635)<=tolerance&&std::abs(by-y*635)<=tolerance&&
                   std::abs(bw-w*635)<=tolerance&&std::abs(bh-h*635)<=tolerance;
        };
        // Some engines report the unrotated transform; others report its
        // rotated axis-aligned rectangle. Count BOTH as candidates even for
        // resize, so a rotated overlap cannot make another shape look unique.
        bool match=matches(g.x,g.y,g.w,g.h);
        if(rotated){
            const double angle=double(g.rotation)*3.141592653589793/10800000.0;
            const double cs=std::abs(std::cos(angle)),sn=std::abs(std::sin(angle));
            const double bw=g.w*cs+g.h*sn,bh=g.w*sn+g.h*cs;
            match=match||matches(g.x+(g.w-bw)/2,g.y+(g.h-bh)/2,bw,bh);
        }
        if(!match)continue;
        if(found>=0)return -1;
        found=k;
    }
    if(found>=0&&!allowRotated&&objects[found].rotation%21600000!=0)return -1;
    return found;
}
// Apply a canvas gesture in LOK twips to verified geometry.
// Rotated objects may translate or rotate, but cannot resize from an
// axis-aligned bounding rectangle without a local-coordinate transform.
// Handles 1..8 resize, 9 rotates, 10 translates. Reject crossing handles
// instead of silently flipping a shape or changing its identity.
inline bool nativeCanvasTransform(const NativeGeometry& original,int handle,qint64 dx,qint64 dy,qint64 angle,NativeGeometry* out){
    if(!out||handle<1||handle>10||dx< -1000000||dx>1000000||dy< -1000000||dy>1000000||
       angle< -10800000||angle>10800000||(handle<=8&&original.rotation%21600000!=0))return false;
    auto g=original;const qint64 x=dx*635,y=dy*635;
    if(handle==10){g.x+=x;g.y+=y;}
    else if(handle==9){g.rotation=(g.rotation+angle)%21600000;}
    else{
        if(handle==1||handle==4||handle==6){g.x+=x;g.w-=x;}
        if(handle==3||handle==5||handle==8)g.w+=x;
        if(handle==1||handle==2||handle==3){g.y+=y;g.h-=y;}
        if(handle==6||handle==7||handle==8)g.h+=y;
    }
    if(g.x< -1000000000LL||g.x>1000000000LL||g.y< -1000000000LL||g.y>1000000000LL||
       g.w<=0||g.w>1000000000LL||g.h<=0||g.h>1000000000LL)return false;
    *out=g;return true;
}
// Inspector size is absolute, not a delta calculated from rounded engine bounds.
inline bool nativeInspectorResize(const NativeGeometry& original,qint64 widthTwips,qint64 heightTwips,NativeGeometry* out){
    if(!out||original.rotation%21600000!=0||widthTwips<=0||heightTwips<=0||
       widthTwips>1000000||heightTwips>1000000)return false;
    auto changed=original;changed.w=widthTwips*635;changed.h=heightTwips*635;
    *out=changed;return true;
}
struct NativeLayer {unsigned shapeId=0;QString name,kind;};
Result nativeLayers(const QByteArray& xml,QList<NativeLayer>* layers);
Result patchNativeLayerOrder(const QByteArray& xml,unsigned shapeId,unsigned adjacentId,int direction,QByteArray* output);
Result createNativeLayerOrderCopy(const QString& source,const QString& destination,int slide1,unsigned shapeId,unsigned adjacentId,int direction,const QByteArray& expectedSource={});
struct NativeGeometryEdit {NativeGeometry expected,replacement;};
enum class NativeAlignment {Left,Center,Right,Top,Middle,Bottom};
Result planNativeAlignment(const QList<NativeGeometry>& objects,NativeAlignment alignment,QList<NativeGeometryEdit>* edits);
Result patchNativeGeometryBatch(const QByteArray& xml,const QList<NativeGeometryEdit>& edits,QByteArray* output);
Result createNativeGeometryBatchCopy(const QString& source,const QString& destination,int slide1,const QList<NativeGeometryEdit>& edits,const QByteArray& expectedSource={});
Result nativeGeometry(const QByteArray& xml,QList<NativeGeometry>* objects);
// Resolve only a top-level picture's embedded raster relationship. Replacing
// the media part changes every use of that part, but no slide XML or timing.
Result nativePictureRelationship(const QByteArray& xml,unsigned shapeId,QString* relationship);
Result nativePictureMedia(const QString& source,int slide1,unsigned shapeId,QString* media);
Result createNativePictureCopy(const QString& source,const QString& destination,int slide1,unsigned shapeId,
                               const QString& expectedMedia,const QByteArray& replacement,const QByteArray& expectedSource={});
// Pair two explicitly selected top-level objects by a unique PowerPoint
// Morph name, preserving shape IDs and existing animation targets.
Result patchMorphObjectName(const QByteArray& xml,const NativeGeometry& expected,const QString& name,QByteArray* output);
Result createMorphPairCopy(const QString& source,const QString& destination,int firstSlide1,const NativeGeometry& from,const NativeGeometry& to,const Options& options,const QByteArray& expectedSource={});
Result patchNativeGeometry(const QByteArray& xml,const NativeGeometry& expected,const NativeGeometry& replacement,QByteArray* output);
Result createNativeGeometryCopy(const QString& source,const QString& destination,int slide1,const NativeGeometry& expected,const NativeGeometry& replacement,const QByteArray& expectedSource={});
Result nativeTextRuns(const QByteArray& xml,QList<NativeTextRun>* runs);
struct NativeTextEdit { int index=-1; NativeTextRun expected; QString replacement; };
Result patchNativeTextBatch(const QByteArray& xml,const QList<NativeTextEdit>& edits,QByteArray* output);
Result createNativeTextBatchCopy(const QString& source,const QString& destination,int slide1,const QList<NativeTextEdit>& edits,const QByteArray& expectedSource={});
Result patchNativeTextRun(const QByteArray& xml,int index,const NativeTextRun& expected,const QString& replacement,QByteArray* output);
Result createNativeTextCopy(const QString& source,const QString& destination,int slide1,int index,const NativeTextRun& expected,const QString& replacement,const QByteArray& expectedSource={});
// Edit only numeric attributes of an independently decoded slide-start effect.
Result patchNativeAutomaticTiming(const QByteArray& xml,unsigned shapeId,int expectedDelay,int expectedDuration,int delay,int duration,QByteArray* output);
Result createNativeAutomaticTimingCopy(const QString& source,const QString& destination,int slide1,unsigned shapeId,int expectedDelay,int expectedDuration,int delay,int duration,const QByteArray& expectedSource={});
struct NativeTimingEdit { unsigned shapeId=0; int expectedDelay=0,expectedDuration=0,delay=0,duration=0; };
Result patchNativeAutomaticTimingBatch(const QByteArray& xml,const QList<NativeTimingEdit>& edits,QByteArray* output);
Result createNativeAutomaticTimingBatchCopy(const QString& source,const QString& destination,int slide1,const QList<NativeTimingEdit>& edits,const QByteArray& expectedSource={});
// Keys are 1-based slide positions in presentation order, not package names.
Result createNativeAutomaticTimingDeckCopy(const QString& source,const QString& destination,const QMap<int,QList<NativeTimingEdit>>& edits,const QByteArray& expectedSource={});
enum class AnimationTrigger { Click, WithPrevious, AfterPrevious, SlideStart };
// Extra transition filters use standard PresentationML animEffect values.
enum class AnimationFilter { None, Wipe, Blinds, Circle, Diamond, Dissolve, Wheel, Checkerboard, Split, FlyLeft, FlyRight, FlyTop, FlyBottom, Zoom, TurnAndGrow };
struct AnimationOptions { unsigned shapeId = 0; bool fade = false; int durationMs = 500; int delayMs = 0; AnimationTrigger trigger=AnimationTrigger::Click; bool exit = false; AnimationFilter filter=AnimationFilter::None; QString motionPath; int spinDegrees=0; int scalePercent=0; bool autoReverse=false; bool holdFinal=true; int repeatCount=1; int smoothStart=0,smoothEnd=0; };
inline bool emphasisEffect(const AnimationOptions& o){return !o.motionPath.isEmpty()||o.spinDegrees!=0||o.scalePercent!=0;}
inline bool timedEffect(const AnimationOptions& o){return o.fade||o.filter!=AnimationFilter::None||emphasisEffect(o);}
struct AnimationTiming { int click=0, startMs=0, endMs=0; };
// Deterministic timeline: click groups or one verified automatic entrance group.
Result planAnimation(const QList<AnimationOptions>& effects,QList<AnimationTiming>* timing);
// Move an effect to another timeline slot while retaining the trigger
// at every slot. Validate the final sequence atomically, not intermediate
// swaps (which can briefly break an entrance/exit dependency).
inline Result moveAnimationSlot(QList<AnimationOptions>* effects,int row,int delta){
    if(!effects||row<0||row>=effects->size()||!delta||delta<=-effects->size()||delta>=effects->size()||row+delta<0||row+delta>=effects->size())
        return {false,QStringLiteral("Không thể di chuyển hiệu ứng tới vị trí này.")};
    auto candidate=*effects;const int next=row+delta;
    candidate.move(row,next);
    for(int i=qMin(row,next);i<=qMax(row,next);++i)candidate[i].trigger=effects->at(i).trigger;
    QList<AnimationTiming> plan;
    const auto valid=planAnimation(candidate,&plan);
    if(valid.ok)*effects=candidate;
    return valid;
}
// Student-friendly presets: one click per object, one click for a cascade, or all together.
enum class AnimationPreset { AppearClickEach, ClickEach, Cascade, Together };
inline Result makeAnimationPreset(const QList<Shape>& shapes, AnimationPreset preset,
                                  QList<AnimationOptions>* output) {
    if(!output || shapes.isEmpty() || shapes.size()>100)
        return {false,QStringLiteral("Chọn từ 1 đến 100 đối tượng; không cắt bớt danh sách.")};
    if(preset!=AnimationPreset::AppearClickEach && preset!=AnimationPreset::ClickEach &&
       preset!=AnimationPreset::Cascade && preset!=AnimationPreset::Together)
        return {false,QStringLiteral("Kiểu hoạt ảnh không hợp lệ.")};
    QList<AnimationOptions> candidate;
    for(const auto& shape:shapes){
        AnimationOptions effect;
        effect.shapeId=shape.id;
        effect.fade=preset!=AnimationPreset::AppearClickEach;
        if(!effect.fade)effect.durationMs=100;
        if(!candidate.isEmpty()){
            if(preset==AnimationPreset::Cascade)effect.trigger=AnimationTrigger::AfterPrevious;
            else if(preset==AnimationPreset::Together)effect.trigger=AnimationTrigger::WithPrevious;
        }
        candidate.append(effect);
    }
    QList<AnimationTiming> timing;
    const auto valid=planAnimation(candidate,&timing);
    if(!valid.ok)return valid;
    *output=candidate;
    return {true,{}};
}
// Preserve source order, even if the UI selection arrived in another order.
// Unknown IDs and duplicate IDs must not silently select a different object.
inline Result selectPresetShapes(const QList<Shape>& all,const QList<unsigned>& ids,QList<Shape>* output){
    if(!output||ids.isEmpty()||ids.size()>100)
        return {false,QStringLiteral("Chọn từ 1 đến 100 đối tượng.")};
    QList<Shape> selected;
    for(const auto& shape:all){
        if(ids.contains(shape.id)){
            for(const auto& previous:selected)if(previous.id==shape.id)
                return {false,QStringLiteral("ID đối tượng bị trùng.")};
            selected.append(shape);
        }
    }
    if(selected.size()!=ids.size())
        return {false,QStringLiteral("Không xác minh được danh sách đối tượng.")};
    *output=selected;return {true,{}};
}
QList<Shape> slideShapes(const QString& source, int slide1, QString* error, bool allowExisting=false, bool* hasTiming=nullptr);
// Remove only a verified direct slide timing element, never transition or shape content.
Result clearAnimationXml(const QByteArray& xml,QByteArray* output);
Result createClearAnimationCopy(const QString& source,const QString& destination,int slide1, const QByteArray& expectedSource = {});
// Inclusive range, already static slides left unchanged; malformed XML aborts the entire copy.
Result createClearAnimationRangeCopy(const QString& source,const QString& destination,int first,int last,const QByteArray& expectedSource = {});
Result patchAnimationXml(const QByteArray& xml, const AnimationOptions& options, QByteArray* output);
Result createAnimationCopy(const QString& source, const QString& destination, int slide1, const AnimationOptions& options, const QByteArray& expectedSource = {});
Result patchAnimationSequenceXml(const QByteArray& xml, const QList<AnimationOptions>& effects, QByteArray* output);
Result createAnimationSequenceCopy(const QString& source, const QString& destination, int slide1, const QList<AnimationOptions>& effects, const QByteArray& expectedSource = {});
// Decode only sequences that can be reproduced exactly by our timing writer.
Result readAnimationSequenceXml(const QByteArray& xml,QList<AnimationOptions>* effects);
Result readAnimationSequence(const QString& source,int slide1,QList<AnimationOptions>* effects);
// Explicit replacement: remove old timing only in a temporary working copy, then validate the new sequence.
Result replaceAnimationSequenceXml(const QByteArray& xml,const QList<AnimationOptions>& effects,QByteArray* output);
Result createReplaceAnimationSequenceCopy(const QString& source,const QString& destination,int slide1,const QList<AnimationOptions>& effects,const QByteArray& expectedSource = {});
// Insert an editable DrawingML object without rewriting existing objects,
// timing or relationships. Coordinates are absolute EMU.
struct NativeShapeOptions {
    QString kind=QStringLiteral("text"),text,fill=QStringLiteral("E8E0CD"),ink=QStringLiteral("292524");
    qint64 x=0,y=0,w=0,h=0;int fontSize=2400;
};
Result patchNativeShapeXml(const QByteArray& xml,const NativeShapeOptions& options,QByteArray* output);
Result patchNativePictureXml(const QByteArray& xml,const NativeShapeOptions& geometry,const QString& relation,QByteArray* output);
Result createNativeInsertPictureCopy(const QString& source,const QString& destination,int slide1,
                                     const NativeShapeOptions& geometry,const QByteArray& image,const QByteArray& expectedSource={});
Result createNativeShapeCopy(const QString& source,const QString& destination,int slide1,const NativeShapeOptions& options,const QByteArray& expectedSource={});
// Generate editable shapes only in a verified blank slide of a saved copy.
Result patchDiagramXml(const QByteArray& xml,qint64 width,qint64 height,const pptdiagram::Options& options,QByteArray* output);
Result createDiagramCopy(const QString& source,const QString& destination,int slide1,const pptdiagram::Options& options,const QByteArray& expectedSource={});
// Modify the actual referenced master part, not individual slides.
QStringList masterEntries(const QString& source, QString* error);
Result patchMasterBackground(const QByteArray& xml, const QString& rgb, QByteArray* output);
Result createMasterBackgroundCopy(const QString& source, const QString& destination, const QString& entry, const QString& rgb, const QByteArray& expectedSource = {});
}
