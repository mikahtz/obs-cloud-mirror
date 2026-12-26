#include "cloud-mirror-dialog.hpp"

#include "../cloud/oauth-manager.hpp"
#include "../core/config-manager.hpp"
#include "../core/helpers.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMetaObject>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <thread>

namespace CloudMirror {

namespace {

// Optional compile-time OAuth Client IDs (if building with pre-registered desktop apps)
std::string builtin_client_id(CloudProviderType provider) {
    switch (provider) {
    case CloudProviderType::Dropbox:
#ifdef CLOUD_MIRROR_DROPBOX_CLIENT_ID
        return CLOUD_MIRROR_DROPBOX_CLIENT_ID;
#else
        return {};
#endif
    case CloudProviderType::GoogleDrive:
#ifdef CLOUD_MIRROR_GDRIVE_CLIENT_ID
        return CLOUD_MIRROR_GDRIVE_CLIENT_ID;
#else
        return {};
#endif
    }
    return {};
}

std::string builtin_client_secret(CloudProviderType provider) {
    switch (provider) {
    case CloudProviderType::Dropbox:
#ifdef CLOUD_MIRROR_DROPBOX_CLIENT_SECRET
        return CLOUD_MIRROR_DROPBOX_CLIENT_SECRET;
#else
        return {};
#endif
    case CloudProviderType::GoogleDrive:
#ifdef CLOUD_MIRROR_GDRIVE_CLIENT_SECRET
        return CLOUD_MIRROR_GDRIVE_CLIENT_SECRET;
#else
        return {};
#endif
    }
    return {};
}

} // namespace

CloudMirrorDialog::CloudMirrorDialog(QWidget *parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("OBS Cloud Mirror — Configuración"));
    setMinimumSize(560, 460);

    auto *main_layout = new QVBoxLayout(this);
    auto *tabs = new QTabWidget(this);
    tabs->addTab(build_capture_tab(), QStringLiteral("Señal y Audio"));
    tabs->addTab(build_accounts_tab(), QStringLiteral("Cuentas Cloud"));
    main_layout->addWidget(tabs);

    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Save)->setText(QStringLiteral("Guardar"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Cancelar"));
    connect(buttons, &QDialogButtonBox::accepted, this, &CloudMirrorDialog::save_and_close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    main_layout->addWidget(buttons);

    load_from_config();
    refresh_provider_states();
}

QWidget *CloudMirrorDialog::build_capture_tab() {
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);

    auto *signal_group = new QGroupBox(QStringLiteral("Intercepción sin re-codificación"), page);
    auto *form = new QFormLayout(signal_group);

    target_combo_ = new QComboBox(signal_group);
    target_combo_->addItem(QStringLiteral("Horizontal (Programa principal)"),
                           static_cast<int>(CaptureTarget::Horizontal));
    target_combo_->addItem(QStringLiteral("Vertical (Aitum Vertical)"),
                           static_cast<int>(CaptureTarget::Vertical));
    target_combo_->addItem(QStringLiteral("Ambas (Horizontal + Vertical)"),
                           static_cast<int>(CaptureTarget::Both));
    form->addRow(QStringLiteral("Señal a interceptar:"), target_combo_);

    // Horizontal (OBS main stream) audio track selector
    auto *h_audio_box = new QWidget(signal_group);
    auto *h_audio_vbox = new QVBoxLayout(h_audio_box);
    h_audio_vbox->setContentsMargins(0, 0, 0, 0);
    h_audio_vbox->setSpacing(4);
    h_match_output_check_ = new QCheckBox(
        QStringLiteral("Usar la misma pista del stream principal (OBS)"), h_audio_box);
    h_audio_vbox->addWidget(h_match_output_check_);
    h_audio_tracks_row_ = new QWidget(h_audio_box);
    auto *h_tracks_layout = new QHBoxLayout(h_audio_tracks_row_);
    h_tracks_layout->setContentsMargins(18, 0, 0, 0);
    h_tracks_layout->setSpacing(12);
    for (int i = 0; i < 6; ++i) {
        auto *cb = new QCheckBox(QString::number(i + 1), h_audio_tracks_row_);
        h_audio_track_checks_[i] = cb;
        h_tracks_layout->addWidget(cb);
    }
    h_tracks_layout->addStretch();
    h_audio_vbox->addWidget(h_audio_tracks_row_);
    h_independent_audio_check_ = new QCheckBox(
        QStringLiteral("Crear pista independiente SOLO para el VOD horizontal si la transmisión usa otra"),
        h_audio_box);
    h_independent_audio_check_->setStyleSheet(QStringLiteral("margin-left: 18px; font-size: 11px;"));
    h_audio_vbox->addWidget(h_independent_audio_check_);
    form->addRow(QStringLiteral("Audio Horizontal:"), h_audio_box);

    // Vertical (Aitum Vertical) audio track selector
    auto *v_audio_box = new QWidget(signal_group);
    auto *v_audio_vbox = new QVBoxLayout(v_audio_box);
    v_audio_vbox->setContentsMargins(0, 0, 0, 0);
    v_audio_vbox->setSpacing(4);
    v_match_output_check_ = new QCheckBox(
        QStringLiteral("Usar la misma pista de Aitum Vertical"), v_audio_box);
    v_audio_vbox->addWidget(v_match_output_check_);
    v_audio_tracks_row_ = new QWidget(v_audio_box);
    auto *v_tracks_layout = new QHBoxLayout(v_audio_tracks_row_);
    v_tracks_layout->setContentsMargins(18, 0, 0, 0);
    v_tracks_layout->setSpacing(12);
    for (int i = 0; i < 6; ++i) {
        auto *cb = new QCheckBox(QString::number(i + 1), v_audio_tracks_row_);
        v_audio_track_checks_[i] = cb;
        v_tracks_layout->addWidget(cb);
    }
    v_tracks_layout->addStretch();
    v_audio_vbox->addWidget(v_audio_tracks_row_);
    v_independent_audio_check_ = new QCheckBox(
        QStringLiteral("Crear pista independiente SOLO para el VOD vertical si la transmisión usa otra"),
        v_audio_box);
    v_independent_audio_check_->setStyleSheet(QStringLiteral("margin-left: 18px; font-size: 11px;"));
    v_audio_vbox->addWidget(v_independent_audio_check_);
    form->addRow(QStringLiteral("Audio Vertical:"), v_audio_box);

    auto *audio_hint = new QLabel(
        QStringLiteral("Si desmarcas la casilla de coincidencia y eliges una pista diferente "
                       "(ej. stream en 1 y VOD en 2, o vertical en 3 y VOD vertical en 4), "
                       "el plugin crea esa pista AAC únicamente para ese VOD sin tocar tu directo."),
        signal_group);
    audio_hint->setWordWrap(true);
    audio_hint->setStyleSheet(QStringLiteral("color: #888; font-size: 11px;"));
    form->addRow(QString(), audio_hint);

    connect(h_match_output_check_, &QCheckBox::toggled,
            this, &CloudMirrorDialog::update_audio_controls_state);
    connect(v_match_output_check_, &QCheckBox::toggled,
            this, &CloudMirrorDialog::update_audio_controls_state);

    auto_start_check_ = new QCheckBox(
        QStringLiteral("Iniciar subida automáticamente al comenzar el directo"), signal_group);
    form->addRow(QString(), auto_start_check_);

    layout->addWidget(signal_group);

    auto *dest_group = new QGroupBox(QStringLiteral("Destino en la nube"), page);
    auto *dest_form = new QFormLayout(dest_group);

    provider_combo_ = new QComboBox(dest_group);
    provider_combo_->addItem(QStringLiteral("Dropbox"),
                             static_cast<int>(CloudProviderType::Dropbox));
    provider_combo_->addItem(QStringLiteral("Google Drive"),
                             static_cast<int>(CloudProviderType::GoogleDrive));
    dest_form->addRow(QStringLiteral("Servicio activo:"), provider_combo_);

    format_combo_ = new QComboBox(dest_group);
    format_combo_->addItem(QStringLiteral("Fragmented MP4 (.mp4) — Compatible y seguro"),
                           static_cast<int>(ContainerFormat::FragmentedMP4));
    format_combo_->addItem(QStringLiteral("Matroska (.mkv) — Máxima tolerancia a cortes"),
                           static_cast<int>(ContainerFormat::Matroska));
    dest_form->addRow(QStringLiteral("Formato de contenedor:"), format_combo_);

    remote_folder_edit_ = new QLineEdit(dest_group);
    remote_folder_edit_->setPlaceholderText(QStringLiteral("/OBS-Backups"));
    dest_form->addRow(QStringLiteral("Carpeta remota (Dropbox):"), remote_folder_edit_);

    gdrive_folder_id_edit_ = new QLineEdit(dest_group);
    gdrive_folder_id_edit_->setPlaceholderText(
        QStringLiteral("Opcional: Folder ID o URL completa de Google Drive"));
    dest_form->addRow(QStringLiteral("Carpeta Google Drive (ID/URL):"), gdrive_folder_id_edit_);

    filename_preset_combo_ = new QComboBox(dest_group);
    filename_preset_combo_->addItem(QStringLiteral("Estándar (stream_horizontal_fecha_hora)"),
                                    QStringLiteral("stream_{kind}_{date}_{time}"));
    filename_preset_combo_->addItem(QStringLiteral("Fecha primero (fecha_hora_horizontal)"),
                                    QStringLiteral("{date}_{time}_{kind}"));
    filename_preset_combo_->addItem(QStringLiteral("VOD compacto (VOD_fecha_hora)"),
                                    QStringLiteral("VOD_{date}_{time}"));
    filename_preset_combo_->addItem(QStringLiteral("Personalizado"), QString());
    dest_form->addRow(QStringLiteral("Estilo de nombre:"), filename_preset_combo_);

    filename_template_edit_ = new QLineEdit(dest_group);
    filename_template_edit_->setPlaceholderText(QStringLiteral("stream_{kind}_{date}_{time}"));
    dest_form->addRow(QStringLiteral("Plantilla nombre:"), filename_template_edit_);

    filename_preview_label_ = new QLabel(dest_group);
    filename_preview_label_->setStyleSheet(QStringLiteral("color: #2ecc71; font-size: 11px;"));
    dest_form->addRow(QStringLiteral("Vista previa:"), filename_preview_label_);

    connect(filename_preset_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) {
                QString preset = filename_preset_combo_->currentData().toString();
                if (!preset.isEmpty()) {
                    filename_template_edit_->setText(preset);
                }
            });
    connect(filename_template_edit_, &QLineEdit::textChanged,
            this, &CloudMirrorDialog::update_filename_preview);
    connect(format_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &CloudMirrorDialog::update_filename_preview);
    connect(target_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) {
                update_audio_controls_state();
                update_filename_preview();
            });

    chunk_size_mb_spin_ = new QSpinBox(dest_group);
    chunk_size_mb_spin_->setRange(1, 32);
    chunk_size_mb_spin_->setSuffix(QStringLiteral(" MB"));
    dest_form->addRow(QStringLiteral("Tamaño de bloque (chunk):"), chunk_size_mb_spin_);

    max_buffer_mb_spin_ = new QSpinBox(dest_group);
    max_buffer_mb_spin_->setRange(16, 512);
    max_buffer_mb_spin_->setSuffix(QStringLiteral(" MB"));
    dest_form->addRow(QStringLiteral("Buffer máximo en RAM:"), max_buffer_mb_spin_);

    layout->addWidget(dest_group);
    layout->addStretch();
    return page;
}

QWidget *CloudMirrorDialog::build_provider_box(CloudProviderType provider,
                                               ProviderWidgets &w) {
    auto *box = new QGroupBox(QString::fromUtf8(provider_display_name(provider)), this);
    auto *vbox = new QVBoxLayout(box);

    auto *top_row = new QHBoxLayout();
    w.status_label = new QLabel(QStringLiteral("Desconectado"), box);
    w.connect_btn = new QPushButton(
        QStringLiteral("Iniciar sesión en %1")
            .arg(QString::fromUtf8(provider_display_name(provider))),
        box);
    w.disconnect_btn = new QPushButton(QStringLiteral("Cerrar sesión"), box);

    top_row->addWidget(w.status_label, 1);
    top_row->addWidget(w.connect_btn);
    top_row->addWidget(w.disconnect_btn);
    vbox->addLayout(top_row);

    // Collapsible advanced section (hidden by default so UI is just a 1-click browser popup)
    w.advanced_toggle = new QToolButton(box);
    w.advanced_toggle->setText(QStringLiteral("Opciones avanzadas (App OAuth propia)"));
    w.advanced_toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    w.advanced_toggle->setArrowType(Qt::RightArrow);
    w.advanced_toggle->setCheckable(true);
    w.advanced_toggle->setChecked(false);
    w.advanced_toggle->setStyleSheet(QStringLiteral("border: none; color: #888; font-size: 11px;"));
    vbox->addWidget(w.advanced_toggle);

    w.advanced_panel = new QWidget(box);
    auto *adv_form = new QFormLayout(w.advanced_panel);
    adv_form->setContentsMargins(12, 4, 0, 0);
    w.client_id_edit = new QLineEdit(w.advanced_panel);
    w.client_id_edit->setPlaceholderText(QStringLiteral("OAuth Client ID / App Key"));
    w.client_secret_edit = new QLineEdit(w.advanced_panel);
    w.client_secret_edit->setEchoMode(QLineEdit::Password);
    w.client_secret_edit->setPlaceholderText(QStringLiteral("Opcional (PKCE)"));
    adv_form->addRow(QStringLiteral("Client ID:"), w.client_id_edit);
    adv_form->addRow(QStringLiteral("Client Secret:"), w.client_secret_edit);
    w.advanced_panel->setVisible(false);
    vbox->addWidget(w.advanced_panel);

    connect(w.advanced_toggle, &QToolButton::toggled, this, [&w](bool checked) {
        w.advanced_panel->setVisible(checked);
        w.advanced_toggle->setArrowType(checked ? Qt::DownArrow : Qt::RightArrow);
    });

    connect(w.connect_btn, &QPushButton::clicked, this,
            [this, provider]() { handle_connect(provider); });
    connect(w.disconnect_btn, &QPushButton::clicked, this,
            [this, provider]() { handle_disconnect(provider); });

    return box;
}

QWidget *CloudMirrorDialog::build_accounts_tab() {
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);

    auto *note = new QLabel(
        QStringLiteral("Pulsa \"Iniciar sesión\" para abrir tu navegador y autorizar la cuenta. "
                       "La sesión se guarda cifrada de forma segura en tu PC (Windows DPAPI)."),
        page);
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color: #888; font-size: 11px; margin-bottom: 6px;"));
    layout->addWidget(note);

    layout->addWidget(build_provider_box(CloudProviderType::Dropbox, dropbox_ui_));
    layout->addWidget(build_provider_box(CloudProviderType::GoogleDrive, gdrive_ui_));
    layout->addStretch();
    return page;
}

uint8_t CloudMirrorDialog::selected_mask_from(const std::array<QCheckBox *, 6> &checks) const {
    uint8_t mask = 0;
    for (int i = 0; i < 6; ++i) {
        if (checks[i] && checks[i]->isChecked()) {
            mask |= static_cast<uint8_t>(1u << i);
        }
    }
    return (mask != 0) ? mask : 0x01;
}

void CloudMirrorDialog::update_audio_controls_state() {
    auto target = static_cast<CaptureTarget>(target_combo_->currentData().toInt());
    bool use_h = (target == CaptureTarget::Horizontal || target == CaptureTarget::Both);
    bool use_v = (target == CaptureTarget::Vertical || target == CaptureTarget::Both);

    h_match_output_check_->setEnabled(use_h);
    h_audio_tracks_row_->setEnabled(use_h && !h_match_output_check_->isChecked());
    h_independent_audio_check_->setEnabled(use_h && !h_match_output_check_->isChecked());

    v_match_output_check_->setEnabled(use_v);
    v_audio_tracks_row_->setEnabled(use_v && !v_match_output_check_->isChecked());
    v_independent_audio_check_->setEnabled(use_v && !v_match_output_check_->isChecked());
}

void CloudMirrorDialog::load_from_config() {
    PluginConfig cfg = ConfigManager::instance().get_config();

    target_combo_->setCurrentIndex(
        target_combo_->findData(static_cast<int>(cfg.capture_target)));
    h_match_output_check_->setChecked(cfg.horizontal_match_output_audio);
    h_independent_audio_check_->setChecked(cfg.horizontal_create_independent_audio);
    v_match_output_check_->setChecked(cfg.vertical_match_output_audio);
    v_independent_audio_check_->setChecked(cfg.vertical_create_independent_audio);
    for (int i = 0; i < 6; ++i) {
        h_audio_track_checks_[i]->setChecked((cfg.horizontal_audio_track_mask & (1u << i)) != 0);
        v_audio_track_checks_[i]->setChecked((cfg.vertical_audio_track_mask & (1u << i)) != 0);
    }
    update_audio_controls_state();
    provider_combo_->setCurrentIndex(
        provider_combo_->findData(static_cast<int>(cfg.active_provider)));
    format_combo_->setCurrentIndex(
        format_combo_->findData(static_cast<int>(cfg.container_format)));

    remote_folder_edit_->setText(QString::fromStdString(cfg.remote_folder));
    gdrive_folder_id_edit_->setText(QString::fromStdString(cfg.gdrive_folder_id));
    filename_template_edit_->setText(QString::fromStdString(cfg.filename_template));
    update_filename_preview();
    auto_start_check_->setChecked(cfg.auto_start_with_stream);
    chunk_size_mb_spin_->setValue(
        static_cast<int>(cfg.chunk_size_bytes / (1024 * 1024)));
    max_buffer_mb_spin_->setValue(
        static_cast<int>(cfg.max_buffer_bytes / (1024 * 1024)));

    dropbox_ui_.client_id_edit->setText(QString::fromStdString(cfg.dropbox.client_id));
    dropbox_ui_.client_secret_edit->setText(QString::fromStdString(cfg.dropbox.client_secret));
    gdrive_ui_.client_id_edit->setText(QString::fromStdString(cfg.gdrive.client_id));
    gdrive_ui_.client_secret_edit->setText(QString::fromStdString(cfg.gdrive.client_secret));
}

void CloudMirrorDialog::update_filename_preview() {
    auto fmt = static_cast<ContainerFormat>(format_combo_->currentData().toInt());
    auto target = static_cast<CaptureTarget>(target_combo_->currentData().toInt());
    if (target == CaptureTarget::Both) {
        std::string folder = format_both_vod_folder_name("2026-12-25");
        std::string h_name = format_both_vod_filename(StreamKind::Horizontal, fmt, "2026-12-25");
        std::string v_name = format_both_vod_filename(StreamKind::Vertical, fmt, "2026-12-25");
        filename_preview_label_->setText(
            QString::fromStdString(folder + "/  [" + h_name + "  |  " + v_name + "]"));
        return;
    }
    StreamKind sample_kind = (target == CaptureTarget::Vertical)
                                 ? StreamKind::Vertical
                                 : StreamKind::Horizontal;
    std::string rendered = format_filename_template(
        filename_template_edit_->text().trimmed().toStdString(),
        sample_kind, fmt, "2026-12-25", "15-30-00");
    filename_preview_label_->setText(QString::fromStdString(rendered));
}

void CloudMirrorDialog::refresh_provider_states() {
    PluginConfig cfg = ConfigManager::instance().get_config();
    auto update_one = [](ProviderWidgets &w, const OAuthCredentials &creds) {
        bool connected = creds.is_connected();
        w.status_label->setText(
            connected ? QStringLiteral("<b style='color:#2ecc71;'>● Conectado</b>")
                      : QStringLiteral("<span style='color:#e74c3c;'>● Desconectado</span>"));
        w.disconnect_btn->setVisible(connected);
        w.connect_btn->setText(connected ? QStringLiteral("Reconectar")
                                         : QStringLiteral("Iniciar sesión"));
    };

    update_one(dropbox_ui_, cfg.dropbox);
    update_one(gdrive_ui_, cfg.gdrive);
}

void CloudMirrorDialog::handle_connect(CloudProviderType provider) {
    ProviderWidgets *w = nullptr;
    switch (provider) {
    case CloudProviderType::Dropbox: w = &dropbox_ui_; break;
    case CloudProviderType::GoogleDrive: w = &gdrive_ui_; break;
    }
    if (!w) return;

    PluginConfig cfg = ConfigManager::instance().get_config();
    OAuthCredentials creds = cfg.credentials_for(provider);

    std::string cid = w->client_id_edit->text().trimmed().toStdString();
    if (cid.empty()) cid = builtin_client_id(provider);
    creds.client_id = cid;

    std::string csec = w->client_secret_edit->text().trimmed().toStdString();
    if (csec.empty()) csec = builtin_client_secret(provider);
    creds.client_secret = csec;

    if (creds.client_id.empty()) {
        // Expand the optional advanced panel once and explain clearly why Google/Dropbox/MS require it
        w->advanced_toggle->setChecked(true);
        QMessageBox::information(
            this, QStringLiteral("Configuración única de OAuth"),
            QStringLiteral("Para abrir el inicio de sesión oficial de %1, este plugin necesita un Client ID "
                           "de tu app de escritorio (es gratis y se configura una sola vez).\n\n"
                           "Redirect URI: http://127.0.0.1:53682/callback\n\n"
                           "Pégalo en el panel desplegado abajo y vuelve a pulsar \"Iniciar sesión\".")
                .arg(QString::fromUtf8(provider_display_name(provider))));
        return;
    }

    w->connect_btn->setEnabled(false);
    w->status_label->setText(QStringLiteral("Abriendo navegador..."));

    std::thread([this, provider, creds, w]() mutable {
        std::string err;
        bool ok = OAuthManager::run_interactive_login(provider, creds, err);
        if (ok) {
            ConfigManager::instance().update_credentials(provider, creds);
        }
        QMetaObject::invokeMethod(this, [this, ok, err, provider, w]() {
            w->connect_btn->setEnabled(true);
            refresh_provider_states();
            if (ok) {
                QMessageBox::information(
                    this, QStringLiteral("Sesión iniciada"),
                    QStringLiteral("Conexión exitosa con %1.")
                        .arg(QString::fromUtf8(provider_display_name(provider))));
            } else {
                QMessageBox::warning(this, QStringLiteral("Error al iniciar sesión"),
                                     QString::fromStdString(err));
            }
        });
    }).detach();
}

void CloudMirrorDialog::handle_disconnect(CloudProviderType provider) {
    ConfigManager::instance().clear_credentials(provider);
    refresh_provider_states();
}

void CloudMirrorDialog::save_and_close() {
    PluginConfig cfg = ConfigManager::instance().get_config();

    cfg.capture_target =
        static_cast<CaptureTarget>(target_combo_->currentData().toInt());
    cfg.horizontal_match_output_audio = h_match_output_check_->isChecked();
    cfg.horizontal_create_independent_audio = h_independent_audio_check_->isChecked();
    cfg.horizontal_audio_track_mask = selected_mask_from(h_audio_track_checks_);
    cfg.vertical_match_output_audio = v_match_output_check_->isChecked();
    cfg.vertical_create_independent_audio = v_independent_audio_check_->isChecked();
    cfg.vertical_audio_track_mask = selected_mask_from(v_audio_track_checks_);
    cfg.audio_track_mask = cfg.horizontal_audio_track_mask;
    cfg.active_provider =
        static_cast<CloudProviderType>(provider_combo_->currentData().toInt());
    cfg.container_format =
        static_cast<ContainerFormat>(format_combo_->currentData().toInt());
    cfg.remote_folder = remote_folder_edit_->text().trimmed().toStdString();
    cfg.gdrive_folder_id = extract_gdrive_folder_id(
        gdrive_folder_id_edit_->text().trimmed().toStdString());
    cfg.filename_template = filename_template_edit_->text().trimmed().toStdString();
    cfg.auto_start_with_stream = auto_start_check_->isChecked();
    cfg.chunk_size_bytes = static_cast<size_t>(chunk_size_mb_spin_->value()) * 1024 * 1024;
    cfg.max_buffer_bytes = static_cast<size_t>(max_buffer_mb_spin_->value()) * 1024 * 1024;

    cfg.dropbox.client_id = dropbox_ui_.client_id_edit->text().trimmed().toStdString();
    cfg.dropbox.client_secret = dropbox_ui_.client_secret_edit->text().trimmed().toStdString();
    cfg.gdrive.client_id = gdrive_ui_.client_id_edit->text().trimmed().toStdString();
    cfg.gdrive.client_secret = gdrive_ui_.client_secret_edit->text().trimmed().toStdString();

    ConfigManager::instance().set_config(cfg);
    accept();
}

} // namespace CloudMirror
