#pragma once
#include <QString>
class DocumentTab;
class QWidget;

// Read-only native playback when the editing engine cannot import a PPTX.
// Returns true when the native path handled the request (including errors).
bool canOpenNativePptxReadOnly(const QString& path);
bool openNativePptxReadOnly(QWidget* parent,const QString& path);

// Xử lý các hành động ứng dụng "ppt.*" của ribbon PowerPoint.
// Trả về true nếu id thuộc PowerPoint (đã xử lý).
bool handlePptAction(DocumentTab* tab, const QString& id);
// Inline inspector uses the same native transform command as the resize dialog.
bool resizePptSelection(DocumentTab* tab,int expectedPart,const QString& expectedGraphic,
                        double widthCm,double heightCm);

// Safe direct manipulation of an existing native Morph deck.
void applyNativeCanvasTransform(DocumentTab* tab,int part,const QString& payload,int handle,int dx,int dy,int angle,int absoluteWidth=0,int absoluteHeight=0);
