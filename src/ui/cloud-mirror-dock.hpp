#pragma once

#include <QWidget>

class QLabel;
class QPushButton;
class QTimer;

namespace CloudMirror {

/**
 * Compact OBS dock displaying real-time cloud backup telemetry without
 * interfering with OBS streaming or low-end CPU/GPU budgets.
 */
class CloudMirrorDock : public QWidget {
    Q_OBJECT

public:
    explicit CloudMirrorDock(QWidget *parent = nullptr);

private slots:
    void refresh_telemetry();
    void toggle_backup();
    void open_settings();

private:
    QLabel *provider_label_ = nullptr;
    QLabel *status_label_ = nullptr;
    QLabel *stats_label_ = nullptr;
    QPushButton *toggle_btn_ = nullptr;
    QPushButton *settings_btn_ = nullptr;
    QTimer *timer_ = nullptr;
};

} // namespace CloudMirror
