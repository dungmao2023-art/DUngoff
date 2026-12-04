// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "dung/FormatPolicy.h"

#include <QMainWindow>
#include <QHash>

class QImage;
class QStackedWidget;
class QTabWidget;
class QComboBox;
class QLabel;
class QSlider;
class Ribbon;
class HomePage;
class DocumentTab;
class SidePanel;
class TemplatesPage;
class ToolboxPage;
namespace dung::design { class DesignPage; }
namespace dung::graphics { class ImagePage; }
namespace dung::data { class DataPage; }
class QPushButton;
class QTimer;
class QProgressBar;
namespace shell { class TopBar; class QuickPalette; class IdleWarmup; }

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;
    void openFiles(const QStringList& paths);
    // Chế độ chụp giao diện (kiểm thử): lưu PNG các trang ở nhiều cỡ cửa sổ + nhật ký kiểm tra chồng/cắt chữ.
    int captureShots(const QString& dir);
    int captureFocusedWorkspace(const QStringList& fixtures,const QString& dir);
    int captureCreativeWorkspace(const QString& dir);
    int capturePptWorkspace(const QString& file, const QString& dir);
    int checkFloatLifecycle(const QString& dir);
    int checkOfficeWarmup(const QString& dir);

protected:
    void closeEvent(QCloseEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void changeEvent(QEvent* e) override;
    bool eventFilter(QObject* watched,QEvent* event) override;

private:
    QWidget* buildSidebar();
    QWidget* buildFeedbackPage();
    void showFeedback();
    void showFloatMenu();
    void restoreFromFloat(dung::DocKind kind);
    DocumentTab* current() const;
    void openDialog(const QString& filter = QString());
    void openPath(const QString& path);
    void offerRecovery();  // hộp thoại "Khôi phục phiên trước" nếu còn bản mồ côi
    void newDoc(dung::DocKind kind);
    void addTab(DocumentTab* tab, int position = -1);
    int insertDocumentTab(DocumentTab* tab,int position);
    void revertPresentationEffect(DocumentTab* tab);
    void discardEffectHistory(DocumentTab* tab);
    bool closeTab(int index);
    void showHome();
    void showDocuments();
    void showDonate();
    QWidget* buildDonatePage();
    void showWork(int index);
    void showDrive();
    void showTemplates();
    void showToolbox();
    void showDesign(bool diagram);
    void showImage();
    void showData();
    QWidget* ensureCreativePage(int index);
    void startCreativeWarmup();
    void updateStartupProgress(const QString& detail = {});
    void skipStartupWarmup();
    bool warmNextOfficeTool();
    bool warmOfficeTool(int step);
    void noteOfficeToolUsed(dung::DocKind kind);
    void insertCreativeImage(const QImage& image);
    QString insertOfficeImage(const QImage& image);
    void onCurrentTabChanged();
    void selectDocumentTab(int index);
    void onAppAction(const QString& id);
    void addRecent(const QString& path);
    QStringList recent() const;
    void refreshStatus();
    void showAbout();
    void showPalette();
    void runCommand(const QString& id);   // lệnh của bảng Ctrl+K / liên kết nhanh
    void activateKind(const QString& kind); // thẻ trên cùng: Word/Excel/PowerPoint/PDF
    void applyCompact(bool compact);
    void positionSidebar();

    QStackedWidget* m_stack;
    HomePage* m_home;
    QWidget* m_docArea;
    QWidget* m_feedback = nullptr;
    Ribbon* m_ribbon;
    QTabWidget* m_tabs;
    QHash<DocumentTab*,DocumentTab*> m_effectPrevious; // one hidden previous version per visible deck
    bool m_groupChanging = false;
    QLabel* m_status;
    QLabel* m_roLabel;
    QLabel* m_toolLabel;
    QLabel* m_saveLabel;
    SidePanel* m_side;
    QWidget* m_donate = nullptr;
    TemplatesPage* m_templates;
    ToolboxPage* m_toolbox;
    dung::design::DesignPage* m_design=nullptr;
    dung::design::DesignPage* m_diagram=nullptr;
    dung::graphics::ImagePage* m_image=nullptr;
    dung::data::DataPage* m_data=nullptr;
    shell::IdleWarmup* m_creativeWarmup=nullptr;
    int m_officeWarmStep=0;
    unsigned m_officeUsedMask=0;
    unsigned m_officeWarmFailedMask=0;
    QWidget* m_startupProgress=nullptr;
    QLabel* m_startupDetail=nullptr;
    QProgressBar* m_startupBar=nullptr;
    QPushButton* m_startupSkip=nullptr;
    bool m_startupEngineDone=false;
    bool m_startupSkipped=false;
    bool m_startupEngineFailed=false;
    bool m_startupBusy=false;
    QLabel* m_zoomLabel;
    QSlider* m_zoom;
    shell::TopBar* m_top = nullptr;
    shell::QuickPalette* m_palette = nullptr;
    QWidget* m_sideBar = nullptr;
    QWidget* m_sidebarSlot = nullptr;
    QPushButton* m_sidebarPin = nullptr;
    QTimer* m_sidebarHide = nullptr;
    bool m_sidebarPinned = false;
    QList<QPushButton*> m_navButtons;
    QList<QWidget*> m_navFullOnly;
    bool m_compact = false;
    QWidget* m_floatMenu = nullptr;
    bool m_floatSuppressed = false;
    bool m_restoreMaximized = false;
};
