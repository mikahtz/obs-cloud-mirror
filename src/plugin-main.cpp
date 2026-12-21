#include <obs-frontend-api.h>
#include <obs-module.h>

#include "core/config-manager.hpp"
#include "core/stream-interceptor.hpp"
#include "core/upload-pipeline.hpp"
#include "ui/cloud-mirror-dialog.hpp"
#include "ui/cloud-mirror-dock.hpp"

#include <QAction>
#include <QMainWindow>
#include <QTimer>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("obs-cloud-mirror", "es-ES")

MODULE_EXPORT const char *obs_module_description(void) {
    return "Intercepta la señal codificada de OBS (Horizontal / Aitum Vertical) "
           "sin usar un tercer encoder y la respalda en Dropbox o Google Drive.";
}

namespace {

void on_frontend_event(enum obs_frontend_event event, void *private_data) {
    UNUSED_PARAMETER(private_data);

    switch (event) {
    case OBS_FRONTEND_EVENT_STREAMING_STARTED:
        // Short delay so main stream and Aitum Vertical finish starting encoders
        QTimer::singleShot(1500, []() {
            CloudMirror::UploadPipeline::instance().on_obs_stream_started();
        });
        break;
    case OBS_FRONTEND_EVENT_STREAMING_STOPPING:
    case OBS_FRONTEND_EVENT_STREAMING_STOPPED:
        CloudMirror::UploadPipeline::instance().on_obs_stream_stopped();
        break;
    case OBS_FRONTEND_EVENT_EXIT:
        CloudMirror::UploadPipeline::instance().stop_all();
        CloudMirror::ConfigManager::instance().save();
        break;
    default:
        break;
    }
}

void on_tools_menu_clicked(void *private_data) {
    UNUSED_PARAMETER(private_data);
    auto *main_win = static_cast<QMainWindow *>(obs_frontend_get_main_window());
    CloudMirror::CloudMirrorDialog dlg(main_win);
    dlg.exec();
}

} // namespace

bool obs_module_load(void) {
    blog(LOG_INFO, "[obs-cloud-mirror] Loading v%s (zero-reencode cloud VOD backup)",
         PLUGIN_VERSION);

    CloudMirror::ConfigManager::instance().load();
    CloudMirror::register_interceptor_output();

    obs_frontend_add_event_callback(on_frontend_event, nullptr);

    auto *action = static_cast<QAction *>(
        obs_frontend_add_tools_menu_qaction(obs_module_text("Menu.Tools.Open")));
    if (action) {
        QObject::connect(action, &QAction::triggered, action,
                         []() { on_tools_menu_clicked(nullptr); });
    }

    auto *dock = new CloudMirror::CloudMirrorDock(
        static_cast<QWidget *>(obs_frontend_get_main_window()));
    obs_frontend_add_dock_by_id("obs_cloud_mirror_dock",
                                obs_module_text("Dock.Title"), dock);

    return true;
}

void obs_module_unload(void) {
    CloudMirror::UploadPipeline::instance().stop_all();
    obs_frontend_remove_event_callback(on_frontend_event, nullptr);
    CloudMirror::ConfigManager::instance().save();
    blog(LOG_INFO, "[obs-cloud-mirror] Unloaded");
}
