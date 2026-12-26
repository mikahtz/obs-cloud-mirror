#include "cloud-mirror-dock.hpp"

#include "../core/config-manager.hpp"
#include "../core/upload-pipeline.hpp"
#include "cloud-mirror-dialog.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace CloudMirror {

CloudMirrorDock::CloudMirrorDock(QWidget *parent) : QWidget(parent) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);

    provider_label_ = new QLabel(this);
    provider_label_->setStyleSheet(QStringLiteral("font-weight: bold;"));
    layout->addWidget(provider_label_);

    status_label_ = new QLabel(QStringLiteral("En espera"), this);
    layout->addWidget(status_label_);

    stats_label_ = new QLabel(QStringLiteral("0.0 MB subidos | 0 kbps"), this);
    stats_label_->setWordWrap(true);
    stats_label_->setStyleSheet(QStringLiteral("font-size: 11px; color: #aaa;"));
    layout->addWidget(stats_label_);

    auto *btns = new QHBoxLayout();
    toggle_btn_ = new QPushButton(QStringLiteral("Iniciar backup"), this);
    settings_btn_ = new QPushButton(QStringLiteral("Configurar"), this);
    btns->addWidget(toggle_btn_);
    btns->addWidget(settings_btn_);
    layout->addLayout(btns);
    layout->addStretch();

    connect(toggle_btn_, &QPushButton::clicked, this, &CloudMirrorDock::toggle_backup);
    connect(settings_btn_, &QPushButton::clicked, this, &CloudMirrorDock::open_settings);

    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &CloudMirrorDock::refresh_telemetry);
    timer_->start(1000);

    refresh_telemetry();
}

void CloudMirrorDock::toggle_backup() {
    if (UploadPipeline::instance().is_any_running()) {
        UploadPipeline::instance().stop_all();
    } else {
        UploadPipeline::instance().start_active_targets();
    }
    refresh_telemetry();
}

void CloudMirrorDock::open_settings() {
    CloudMirrorDialog dlg(this);
    dlg.exec();
    refresh_telemetry();
}

void CloudMirrorDock::refresh_telemetry() {
    PluginConfig cfg = ConfigManager::instance().get_config();
    QString target_text;
    switch (cfg.capture_target) {
    case CaptureTarget::Horizontal: target_text = QStringLiteral("Horizontal"); break;
    case CaptureTarget::Vertical: target_text = QStringLiteral("Vertical"); break;
    case CaptureTarget::Both: target_text = QStringLiteral("H + V"); break;
    }

    auto format_mask = [](uint8_t mask) {
        QStringList nums;
        for (int i = 0; i < 6; ++i) {
            if ((mask & (1u << i)) != 0) nums << QString::number(i + 1);
        }
        if (nums.isEmpty()) nums << QStringLiteral("1");
        return nums.join(',');
    };

    QString audio_summary;
    if (cfg.capture_target == CaptureTarget::Horizontal) {
        audio_summary = cfg.horizontal_match_output_audio
                            ? QStringLiteral("Pista: OBS")
                            : QStringLiteral("Pistas: %1").arg(format_mask(cfg.horizontal_audio_track_mask));
    } else if (cfg.capture_target == CaptureTarget::Vertical) {
        audio_summary = cfg.vertical_match_output_audio
                            ? QStringLiteral("Pista: Aitum")
                            : QStringLiteral("Pistas: %1").arg(format_mask(cfg.vertical_audio_track_mask));
    } else {
        QString h_part = cfg.horizontal_match_output_audio
                             ? QStringLiteral("OBS")
                             : format_mask(cfg.horizontal_audio_track_mask);
        QString v_part = cfg.vertical_match_output_audio
                             ? QStringLiteral("Aitum")
                             : format_mask(cfg.vertical_audio_track_mask);
        audio_summary = QStringLiteral("H:%1 V:%2").arg(h_part, v_part);
    }

    provider_label_->setText(
        QStringLiteral("%1 (%2 · %3)")
            .arg(QString::fromUtf8(provider_display_name(cfg.active_provider)))
            .arg(target_text)
            .arg(audio_summary));

    auto list = UploadPipeline::instance().get_telemetry();
    bool running = UploadPipeline::instance().is_any_running();
    toggle_btn_->setText(running ? QStringLiteral("Detener backup")
                                 : QStringLiteral("Iniciar backup"));

    if (list.empty()) {
        status_label_->setText(QStringLiteral("En espera de señal"));
        stats_label_->setText(QStringLiteral("Sin encoder extra · 0.0 MB"));
        return;
    }

    QStringList lines;
    bool has_error = false;
    for (const auto &t : list) {
        double mb_up = static_cast<double>(t.bytes_uploaded) / (1024.0 * 1024.0);
        double mb_buf = static_cast<double>(t.buffered_bytes) / (1024.0 * 1024.0);
        QString kind = (t.kind == StreamKind::Horizontal) ? QStringLiteral("H") : QStringLiteral("V");
        if (t.state == MirrorState::Error) {
            has_error = true;
            lines << QStringLiteral("[%1] Error: %2")
                         .arg(kind, QString::fromStdString(t.last_error));
        } else {
            lines << QStringLiteral("[%1] %2 MB · %3 kbps · RAM %4 MB%5")
                         .arg(kind)
                         .arg(mb_up, 0, 'f', 1)
                         .arg(t.upload_kbps, 0, 'f', 0)
                         .arg(mb_buf, 0, 'f', 1)
                         .arg(t.using_shared_video_encoder ? QStringLiteral(" (0 re-encode)") : QString());
        }
    }

    status_label_->setText(
        has_error ? QStringLiteral("<b style='color:#e74c3c;'>Error de subida</b>")
                  : (running ? QStringLiteral("<b style='color:#2ecc71;'>Subiendo en vivo</b>")
                             : QStringLiteral("Finalizado / En espera")));
    stats_label_->setText(lines.join('\n'));
}

} // namespace CloudMirror
