// SPDX-License-Identifier: MPL-2.0
// Trang "Công cụ": tìm kiếm, nhóm, thẻ công cụ. Mở công cụ ngay trong trang (có nút quay lại).
#pragma once
#include <QWidget>
#include <functional>
class QImage;

class QLabel;
class QLineEdit;
class QScrollArea;
class QStackedWidget;
class QVBoxLayout;
class QTimer;

class ToolboxPage : public QWidget {
    Q_OBJECT
public:
    explicit ToolboxPage(QWidget* parent = nullptr);
    void reload(); // quét lại tool ngoài và vẽ lại danh sách
    void setScreenshotInsertHandler(std::function<QString(const QImage&)> handler) { m_screenshotInsert=std::move(handler); }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    int columnsForWidth() const;
    void rebuild();
    void openTool(const QString& id);
    void closeTool();

    QLineEdit* m_search;
    QStackedWidget* m_stack;
    QWidget* m_listPage;
    QWidget* m_listBody = nullptr;
    QScrollArea* m_scroll;
    QWidget* m_toolPage;
    QVBoxLayout* m_toolLayout;
    QLabel* m_toolTitle;
    QWidget* m_toolWidget = nullptr;
    QWidget* m_timerWidget = nullptr; // preserve stopwatch/countdown while navigating
    QLabel* m_errors;
    QLabel* m_resultCount;
    QTimer* m_resizeDebounce;
    int m_columns = 0;
    std::function<QString(const QImage&)> m_screenshotInsert;
};
