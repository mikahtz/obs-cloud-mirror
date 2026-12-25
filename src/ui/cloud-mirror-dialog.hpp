#pragma once

#include "../core/types.hpp"

#include <QDialog>
#include <array>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QToolButton;

namespace CloudMirror {

struct ProviderWidgets {
    QLabel *status_label = nullptr;
    QPushButton *connect_btn = nullptr;
    QPushButton *disconnect_btn = nullptr;
    QToolButton *advanced_toggle = nullptr;
    QWidget *advanced_panel = nullptr;
    QLineEdit *client_id_edit = nullptr;
    QLineEdit *client_secret_edit = nullptr;
};

class CloudMirrorDialog : public QDialog {
    Q_OBJECT

public:
    explicit CloudMirrorDialog(QWidget *parent = nullptr);

private slots:
    void save_and_close();
    void refresh_provider_states();
    void update_filename_preview();
    void update_audio_controls_state();
    void handle_connect(CloudProviderType provider);
    void handle_disconnect(CloudProviderType provider);

private:
    void load_from_config();
    uint8_t selected_mask_from(const std::array<QCheckBox *, 6> &checks) const;
    QWidget *build_capture_tab();
    QWidget *build_accounts_tab();
    QWidget *build_provider_box(CloudProviderType provider, ProviderWidgets &w);

    QComboBox *target_combo_ = nullptr;
    QCheckBox *h_match_output_check_ = nullptr;
    QCheckBox *h_independent_audio_check_ = nullptr;
    std::array<QCheckBox *, 6> h_audio_track_checks_{};
    QWidget *h_audio_tracks_row_ = nullptr;
    QCheckBox *v_match_output_check_ = nullptr;
    QCheckBox *v_independent_audio_check_ = nullptr;
    std::array<QCheckBox *, 6> v_audio_track_checks_{};
    QWidget *v_audio_tracks_row_ = nullptr;
    QComboBox *provider_combo_ = nullptr;
    QComboBox *format_combo_ = nullptr;
    QLineEdit *remote_folder_edit_ = nullptr;
    QLineEdit *gdrive_folder_id_edit_ = nullptr;
    QComboBox *filename_preset_combo_ = nullptr;
    QLineEdit *filename_template_edit_ = nullptr;
    QLabel *filename_preview_label_ = nullptr;
    QSpinBox *chunk_size_mb_spin_ = nullptr;
    QSpinBox *max_buffer_mb_spin_ = nullptr;
    QCheckBox *auto_start_check_ = nullptr;

    ProviderWidgets dropbox_ui_;
    ProviderWidgets gdrive_ui_;
};

} // namespace CloudMirror
