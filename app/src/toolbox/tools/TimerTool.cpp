// SPDX-License-Identifier: MPL-2.0
// Đồng hồ làm việc: bấm giờ và đếm ngược, giữ trạng thái khi chuyển công cụ.
#include "../ToolRegistry.h"
#include "TimerFormat.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QFrame>
#include <QProgressBar>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace {

class TimerWidget : public QWidget {
public:
    explicit TimerWidget(QWidget* parent) : QWidget(parent) {
        m_clock.start();
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(0, 8, 0, 0);
        v->setSpacing(14);
        auto* panel=new QFrame(this);
        panel->setObjectName(QStringLiteral("TimerPanel"));
        panel->setStyleSheet(QStringLiteral("QFrame#TimerPanel{background:#F4F7FC;border:1px solid #DCE5F2;border-radius:14px;}"));
        auto* pv=new QVBoxLayout(panel);
        pv->setContentsMargins(20,18,20,18);
        auto* heading=new QLabel(tr("ĐỒNG HỒ LÀM VIỆC"),panel);
        heading->setAlignment(Qt::AlignCenter);
        heading->setStyleSheet(QStringLiteral("color:#62738D;font-weight:600;"));
        pv->addWidget(heading);
        m_time = new QLabel(QStringLiteral("00:00:00.0"), this);m_time->setObjectName(QStringLiteral("OfficeTimerDisplay"));
        m_time->setAlignment(Qt::AlignCenter);
        m_time->setStyleSheet(QStringLiteral("font-size:56px;font-weight:700;color:#1C2940;padding:18px;"));
        pv->addWidget(m_time);
        m_progress=new QProgressBar(panel);
        m_progress->setObjectName(QStringLiteral("OfficeTimerProgress"));
        m_progress->setRange(0,1000);
        m_progress->setTextVisible(false);
        m_progress->setFixedHeight(7);
        m_progress->hide();
        pv->addWidget(m_progress);
        v->addWidget(panel);
        m_info = new QLabel(tr("Bấm giờ: chạy từ 0. Đếm ngược: nhập số phút (90), phút:giây (5:30) hoặc giờ:phút:giây."), this);
        m_info->setObjectName(QStringLiteral("OfficeTimerStatus"));
        m_info->setWordWrap(true);
        m_info->setStyleSheet(QStringLiteral("color:#697992;"));
        v->addWidget(m_info);

        auto* presets = new QHBoxLayout;
        for(int minutes:{5,15,25,60}){
            auto* preset=new QPushButton(tr("%1 phút").arg(minutes),this);
            preset->setObjectName(QStringLiteral("OfficeTimerPreset%1").arg(minutes));
            connect(preset,&QPushButton::clicked,this,[this,minutes]{m_input->setText(QString::number(minutes));});
            presets->addWidget(preset);
        }
        presets->addStretch(1);
        auto* row = new QHBoxLayout();
        m_input = new QLineEdit(this);m_input->setObjectName(QStringLiteral("OfficeTimerInput"));
        m_input->setPlaceholderText(tr("Thời gian đếm ngược, ví dụ 5:30"));
        m_toggle = new QPushButton(tr("Bấm giờ ▶"), this);
        m_count = new QPushButton(tr("Đếm ngược ⏳"), this);
        m_reset = new QPushButton(tr("Đặt lại"), this);
        m_toggle->setObjectName(QStringLiteral("OfficeTimerToggle"));
        m_count->setObjectName(QStringLiteral("OfficeTimerCountdown"));
        m_reset->setObjectName(QStringLiteral("OfficeTimerReset"));
        m_input->setMinimumHeight(36);
        v->addWidget(m_input);
        v->addLayout(presets);
        row->addStretch(1);
        row->addWidget(m_toggle);
        row->addWidget(m_count);
        row->addWidget(m_reset);
        v->addLayout(row);
        v->addStretch(1);

        m_tick = new QTimer(this);
        m_tick->setInterval(100);
        connect(m_tick, &QTimer::timeout, this, [this] { refresh(); });
        connect(m_toggle, &QPushButton::clicked, this, [this] { toggleStopwatch(); });
        connect(m_count, &QPushButton::clicked, this, [this] { startCountdown(); });
        connect(m_reset, &QPushButton::clicked, this, [this] { reset(); });
    }

private:
    enum class Mode { Idle, Stopwatch, Countdown };

    qint64 now() const { return m_clock.elapsed(); } // monotonic; unaffected by wall-clock changes

    void toggleStopwatch() {
        if (m_mode == Mode::Stopwatch) { // tạm dừng
            m_acc += now() - m_start;
            m_time->setText(toolbox::formatDuration(m_acc,true));
            m_mode = Mode::Idle;
            m_tick->stop();
            m_toggle->setText(tr("Tiếp tục ▶"));
            m_info->setText(tr("Đã tạm dừng."));
            return;
        }
        if (m_mode == Mode::Countdown) return;
        m_progress->hide(); // a completed countdown must not remain visible in stopwatch mode
        m_start = now();
        m_mode = Mode::Stopwatch;
        m_tick->start();
        m_toggle->setText(tr("Tạm dừng ⏸"));
        m_info->setText(tr("Đang bấm giờ…"));
        m_time->setStyleSheet(QStringLiteral("font-size:56px;font-weight:700;color:#1C2940;padding:18px;"));
        refresh();
    }

    void startCountdown() {
        const qint64 ms = toolbox::parseDuration(m_input->text());
        if (ms < 0) { m_info->setText(tr("Thời gian không hợp lệ. Ví dụ: 90 (phút), 5:30 (phút:giây), 1:02:03.")); return; }
        reset();
        m_total = ms;
        m_start = now();
        m_mode = Mode::Countdown;
        m_tick->start();
        m_info->setText(tr("Đang đếm ngược…"));
        m_toggle->setEnabled(false);
        m_progress->setValue(1000);
        m_progress->show();
        refresh();
    }

    void reset() {
        m_tick->stop();
        m_mode = Mode::Idle;
        m_acc = 0;
        m_total = 0;
        m_progress->hide();
        m_toggle->setEnabled(true);
        m_toggle->setText(tr("Bấm giờ ▶"));
        m_info->setText(tr("Sẵn sàng. Đếm ngược vẫn chạy khi chuyển công cụ, cho đến khi đặt lại hoặc thoát ứng dụng."));
        m_time->setText(QStringLiteral("00:00:00.0"));
        m_time->setStyleSheet(QStringLiteral("font-size:56px;font-weight:700;color:#1C2940;padding:18px;"));
    }

    void refresh() {
        if (m_mode == Mode::Stopwatch) {
            m_time->setText(toolbox::formatDuration(m_acc + now() - m_start, true));
        } else if (m_mode == Mode::Countdown) {
            const qint64 left = m_total - (now() - m_start);
            if (left <= 0) {
                m_tick->stop();
                m_mode = Mode::Idle;
                m_time->setText(QStringLiteral("00:00:00.0"));
                m_time->setStyleSheet(QStringLiteral("font-size:56px;font-weight:700;color:#C62828;padding:18px;"));
                m_info->setText(tr("Hết giờ!"));
                m_progress->setValue(0);
                m_toggle->setEnabled(true);
                QApplication::beep();
                QApplication::alert(window(),5000);
            } else {
                m_time->setText(toolbox::formatDuration(left, true));
                m_progress->setValue(int(1000.0*double(left)/double(m_total)));
            }
        }
    }

    QLabel* m_time;
    QProgressBar* m_progress;
    QLabel* m_info;
    QLineEdit* m_input;
    QPushButton *m_toggle, *m_count, *m_reset;
    QTimer* m_tick;
    QElapsedTimer m_clock;
    Mode m_mode = Mode::Idle;
    qint64 m_start = 0, m_acc = 0, m_total = 0;
};

QWidget* createTimerWidget(QWidget* parent) { return new TimerWidget(parent); }

} // namespace

// Toàn bộ việc "thêm công cụ" nằm ở dòng này (+ 1 dòng trong toolbox.cmake).
DUNG_REGISTER_TOOL(dong_ho, "Đồng hồ", "Bấm giờ và đếm ngược", "Tiện ích", "timer", createTimerWidget)
