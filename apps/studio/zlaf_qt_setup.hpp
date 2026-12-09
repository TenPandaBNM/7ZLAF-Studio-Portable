#pragma once

#include "zlaf_qt_media.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QString>

#include <vector>

namespace zlaf::qt {

/* Returns true ONLY on a genuinely fresh Linux install (no prior QSettings keys and
 * setup/initial_setup_completed not set), or when force_show is explicitly requested.
 * Existing Linux upgrades with pre-existing QSettings keys are automatically marked
 * migrated without showing the first-run dialog or overwriting saved settings. */
bool should_show_linux_initial_setup(QSettings &settings, bool force_show = false);

class LinuxFirstRunSetupDialog : public QDialog {
    Q_OBJECT
public:
    explicit LinuxFirstRunSetupDialog(
        QSettings *settings,
        const QString &override_xdg_data_home = QString(),
        QWidget *parent = nullptr
    );

    void apply_selected_settings();
    void skip_with_defaults();

    /* Accessors for automated --self-test verification */
    QLineEdit *output_dir_edit() const { return output_dir_edit_; }
    QComboBox *theme_combo() const { return theme_combo_; }
    QCheckBox *aero_checkbox() const { return aero_checkbox_; }
    QCheckBox *wayland_opacity_checkbox() const { return wayland_opacity_checkbox_; }
    QSlider *opacity_slider() const { return opacity_slider_; }
    QComboBox *audio_device_combo() const { return audio_device_combo_; }
    QCheckBox *bitperfect_alsa_checkbox() const { return bitperfect_alsa_checkbox_; }
    QComboBox *encoder_backend_combo() const { return encoder_backend_combo_; }
    QCheckBox *cd_autoload_checkbox() const { return cd_autoload_checkbox_; }
    QCheckBox *cd_online_meta_checkbox() const { return cd_online_meta_checkbox_; }
    QCheckBox *xdg_integration_checkbox() const { return xdg_integration_checkbox_; }

protected:
    void reject() override;

private:
    bool is_effective_dark_theme() const;
    void refresh_dialog_theme();
    void refresh_audio_endpoints();
    void update_audio_exclusive_state();
    void update_encoder_budget_label();
    void install_user_xdg_integration(const QString &xdg_data_home) const;

    QSettings *settings_ = nullptr;
    QString override_xdg_data_home_;
    std::vector<AudioEndpointChoice> endpoints_;

    QLineEdit *output_dir_edit_ = nullptr;
    QComboBox *theme_combo_ = nullptr;
    QCheckBox *aero_checkbox_ = nullptr;
    QCheckBox *wayland_opacity_checkbox_ = nullptr;
    QLabel *opacity_label_ = nullptr;
    QSlider *opacity_slider_ = nullptr;

    QComboBox *audio_device_combo_ = nullptr;
    QCheckBox *bitperfect_alsa_checkbox_ = nullptr;
    QLabel *audio_route_note_ = nullptr;

    QComboBox *encoder_backend_combo_ = nullptr;
    QLabel *encoder_budget_note_ = nullptr;
    QCheckBox *cd_autoload_checkbox_ = nullptr;
    QCheckBox *cd_online_meta_checkbox_ = nullptr;

    QCheckBox *xdg_integration_checkbox_ = nullptr;
    QLabel *xdg_integration_note_ = nullptr;
};

} // namespace zlaf::qt
