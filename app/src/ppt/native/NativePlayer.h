// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <memory>
#include <functional>
#include <QString>
class QQuickWindow;
namespace dung::pptmodel { class PresentationModel; }
namespace dung::pptnative {
// A model is owned by the application/session, not by a temporary file.
// All operations on the model and window must run on the GUI thread.
QQuickWindow* createWindow(std::shared_ptr<pptmodel::PresentationModel> model,
                           int slide,bool editorMode,QString* error=nullptr);
bool refreshWindow(QQuickWindow* window,int slide);
void startWindowPlayback(QQuickWindow* window);
using EditGestureCallback=std::function<void(unsigned shapeId,bool committed,const QString& error)>;
void setEditorGestureCallback(QQuickWindow* window,EditGestureCallback callback);
void selectEditorShape(QQuickWindow* window,unsigned shapeId);
int runCli(int argc,char** argv);
}
