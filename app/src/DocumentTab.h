// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <vector>
#include "dung/Engine.h"
#include "recovery/RecoveryStore.h"

#include <QHash>
#include "ppt/PptTransition.h"
#include <QByteArray>
#include <QStringList>
#include <QSet>
#include <QWidget>
#include <memory>
#include <functional>

class QLineEdit;
class QLabel;
class QPushButton;
class QTimer;
class QTabBar;
class QTabWidget;
class QListWidget;
class TileView;
class PdfToolsDialog;

class DocumentTab : public QWidget {
    Q_OBJECT
public:
    DocumentTab(std::unique_ptr<dung::Document> doc, QWidget* parent = nullptr);
    ~DocumentTab() override;
    // Native PDF tabs own a reader directly, without importing through LOK.
    static DocumentTab* openNativePdf(const QString& path,QWidget* parent=nullptr);

    dung::Document* document() const { return m_doc.get(); }
    dung::DocKind kind() const { return m_doc ? m_doc->kind() : dung::DocKind::Drawing; }
    bool readOnly() const { return !m_doc || m_doc->readOnly(); }
    bool hasNativePdfReader() const { return m_pdfReader!=nullptr; }
    bool modifiedForUi() const;
    void focusEditor();
    void findPdfText();
    QString title() const;
    QString activeFilePath() const;
    void setSaveConflictCheck(std::function<bool(const QString&)> check) { m_saveConflictCheck=std::move(check); }
    QString statusText() const;
    // Cache only a successful engine inventory, per open document.
    QStringList documentFontFamilies(bool refresh = false);
    const QHash<QString, QString>& states() const { return m_states; }
    TileView* view() const { return m_view; }

    void runCommand(const QString& uno);
    void copy();
    void cut();
    void paste(bool plainText = false);
    bool save();            // Ctrl+S: lưu vào tệp mới đã chọn trước đó, hoặc hỏi Lưu thành
    bool saveAs();          // luôn hỏi đường dẫn
    bool exportPdf();
    bool printDocument();   // Ctrl+P: xuất bản in (PDF tạm) → xem trước → in
    bool maybeClose();      // hỏi lưu nếu có thay đổi; false = huỷ đóng
    void showExcelTools(int page);
    void excelAction(const QString& id);  // xl:* — cài đặt trong excel/ExcelUi.cpp
    void setZoom(int percent);
    void stepZoom(int direction);
    int zoom() const;
    void adoptRecovered(const recovery::Entry& e);  // bản mở từ phục hồi: xoá bản cũ sau khi đã có bản tự lưu mới / đã lưu
    void setPptNotesMode(bool notes);
    bool pptNotesMode() const { return m_pptNotes; }
    bool setPptMasterMode(bool master);
    bool pptMasterMode() const { return m_pptMaster; }
    void stepPart(int delta);  // chuyển trang/slide trước (-1) hoặc sau (+1)
    // Bản sao có lề mới (mở trong thẻ mới): nhớ tệp gốc thật để tự lưu/phục hồi và "Lưu thành" không đụng tệp gốc.
    void setCopyOrigin(const QString& originalPath);
    void setPptWorkingCopy(const QString& originalPath) { m_pptWorkingCopy=true;setCopyOrigin(originalPath); }
    QString pptWorkingOrigin() const { return !m_savedPath.isEmpty()?m_savedPath:(m_pptWorkingCopy?m_recOrigin:activeFilePath()); }
    void setEffectHistoryPaused(bool paused);
    void showPptIntent(int group=-1);
    bool showNativeTextSelection(bool browseSlide=false);
    bool hasPendingNativeTextDrafts() const {return property("nativeTextPending").toBool();}
    void clearAppliedNativeTextDrafts();
    void restorePptWorkspaceFrom(const DocumentTab* previous);
    void showAnimationPane(bool open=true);
    bool animationPaneOpen() const;
    bool hasPendingNativeTimingDrafts() const {return !m_nativeTimingDrafts.isEmpty();}
    void clearAppliedNativeTimingDrafts();

signals:
    void titleChanged();
    void statusChanged();
    void commandStateChanged(const QString& cmd, const QString& value);
    void savedTo(const QString& path);
    void templateCopyRequested(const QString& path);
    // Open a persisted output as a regular editable document, not a temporary recovery copy.
    void openSavedPresentationRequested(const QString& path);
    // Synchronous: the patched temporary package lives until this returns.
    void applyPresentationRequested(const QString& path,int part,int animationExpectation);
    // Yêu cầu MainWindow mở tệp `patchedPath` (bản sao đã vá) trong thẻ mới; tệp tạm được xoá sau khi tín hiệu trả về.
    void openCopyRequested(const QString& patchedPath, const QString& originalPath, const QString& displayName);

protected:
    void hideEvent(QHideEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    explicit DocumentTab(QWidget* parent);
    void onEngineEvent(int type, const QString& payload);
    void tryFormulaPick(int part,const std::string& sheet,unsigned generation,int retries);
    void rebuildParts();
    void refreshAnimationPane();
    void scheduleAnimationPaneRefresh();
    void refreshPdfComparison();
    void excelSheetMenu(const QPoint& pos);  // excel/ExcelUi.cpp
    bool doSave(const QString& path, bool confirmedReplace);
    bool checkSaveConflict(const QString& path);
    void autosaveTick();
    void dropRecovery();

    std::unique_ptr<dung::Document> m_doc;
    TileView* m_view = nullptr;
    PdfToolsDialog* m_pdfReader = nullptr;
    QLineEdit* m_nameBox = nullptr;
    QLineEdit* m_formula = nullptr;
    QTabBar* m_sheets = nullptr;
    QTabWidget* m_excelTools = nullptr;
    QWidget* m_rangeTools = nullptr;
    QTimer* m_rangeRefresh = nullptr;
    QWidget* m_formulaAssistant = nullptr;
    unsigned m_pickGeneration = 0;
    QListWidget* m_slides = nullptr;
    QLabel* m_pptSlideCount = nullptr;
    QPushButton* m_pptAddSlide = nullptr;
    QPushButton* m_pptDuplicateSlide = nullptr;
    QTimer* m_slideRefresh = nullptr;
    QWidget* m_animationPane = nullptr;
    QPushButton* m_animationToggle = nullptr;
    QListWidget* m_animationList = nullptr;
    QLabel* m_animationSummary = nullptr;
    QByteArray m_animationInventoryKey;
    QMap<int,QList<ppttransition::NativeTimingEdit>> m_nativeTimingDrafts;
    QByteArray m_nativeTimingDraftFingerprint;
    QPushButton* m_animationAdd = nullptr;
    QPushButton* m_animationExit = nullptr;
    QTimer* m_animationRefresh = nullptr;
    QTimer* m_pptIntentRefresh = nullptr;
    int m_pptIntentGroup = -1;
    QSet<int> m_pendingThumbnails;
    QWidget* m_pdfComparison = nullptr;
    QLabel* m_pdfOriginalImage = nullptr;
    QPushButton* m_pdfCompareButton = nullptr;
    int m_pdfComparedPart = -1;
    QString m_pdfComparedPath;
    bool m_pdfComparisonBusy=false;
    int m_pdfRequestedPart=-1;
    QString m_pdfRequestedPath;
    void startPdfComparison();
    std::function<bool(const QString&)> m_saveConflictCheck;
    QString m_savedPath;    // tệp mới mà người dùng đã "Lưu thành" trong phiên này
    QString m_cellAddress;
    bool m_lastMod = false;
    QHash<QString, QString> m_states;
    QStringList m_documentFonts;
    bool m_pptWorkingCopy = false;
    bool m_effectHistoryPaused = false;
    bool m_pptNotes = false;
    bool m_pptMaster = false;
    int m_beforeMasterPart = 0;
    std::vector<std::string> m_normalPartHashes;
    bool m_rebuildingParts = false;
    QTimer* m_autosave = nullptr;
    int m_autosaveDeferrals=0;
    QString m_recId;                  // mã bản phục hồi của tài liệu này trong phiên
    bool m_dirtySinceAutosave = false;
    bool m_featureLossConfirmed = false;  // đã xác nhận mất tính năng của tệp gốc trong phiên này
    bool m_hasAdopted = false;
    QString m_recOrigin;              // tệp gốc thật của bản đã khôi phục (không phải đường dẫn trong thư mục phục hồi)
    bool m_recOriginSet = false;
    recovery::Entry m_adopted;        // bản mồ côi đã mở (xoá khi an toàn)
};
