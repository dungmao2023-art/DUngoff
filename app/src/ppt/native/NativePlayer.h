// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <memory>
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
int runCli(int argc,char** argv);
}
