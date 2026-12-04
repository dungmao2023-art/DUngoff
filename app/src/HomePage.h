// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QWidget>

class QListWidget;
class QLabel;
class QGridLayout;
class QFrame;
class QProgressBar;
class QPushButton;

class HomePage : public QWidget {
    Q_OBJECT
public:
    explicit HomePage(QWidget* parent = nullptr);
    void setRecent(const QStringList& files);
    void setEngineStatus(const QString& text);
    void setPreloadStatus(int completed, const QString& text);
    void setPreloadActions(const QString& nextTool, bool canStop);

signals:
    void skipPreloadTool();
    void stopPreload();
    void newWorkbook();
    void newDocument();
    void newPresentation();
    void openPdf();
    void openWord();
    void openExcel();
    void openPowerPoint();
    void openFile();
    void openPath(const QString& path);
    void openTemplates();
    void openToolbox();

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void relayout();
    QListWidget* m_recent = nullptr;
    QLabel* m_status = nullptr;
    QLabel* m_preloadLabel = nullptr;
    QProgressBar* m_preloadProgress = nullptr;
    QFrame* m_preloadFrame = nullptr;
    QPushButton* m_skipPreloadTool = nullptr;
    QPushButton* m_stopPreload = nullptr;
    QGridLayout* m_featGrid = nullptr;
    QGridLayout* m_quickGrid = nullptr;
    QList<QWidget*> m_feat;
    QList<QWidget*> m_quick;
    int m_featCols = 0;
    int m_quickCols = 0;
};
