/**
 * @file NotificationsSection.h
 * @brief User Settings › Notifications: desktop notifications, sounds, and everything muted or set apart.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/panels/SettingsSection.h"

#include "src/store/NotifySettings.h"

#include <functional>

class QBoxLayout;
class ToggleSwitch;
class QGroupBox;
class QLabel;
class QPushButton;
class QSlider;
class QVBoxLayout;

namespace synapsys::ui {
    class SettingsCard;
    class SettingsRow;

    /**
     * @class NotificationsSection
     * @brief The Notifications page of the user settings; all of it kept on this device.
     */
    class NotificationsSection : public SettingsSection {
        Q_OBJECT

    public:
        /** @brief What a place is called: "#name", a category's name, a person's; empty when it is not known here. */
        using Names = std::function<QString(network::NotifySettings::Kind kind, const QString& id)>;

        explicit NotificationsSection(QWidget* parent = nullptr);

        /** @brief Where the muted list finds names; rebuilds it. */
        void setNames(Names names);

        /** @brief The two columns (settings, muted list), for the page to stack when narrow. */
        QBoxLayout* columns() const { return columns_; }

        void retranslate() override;

    private:
        void rebuildMuted();
        void addMutedRow(const network::NotifySettings::Entry& entry);
        QString detailOf(const network::NotifySettings::Entry& entry) const;

        Names names_;
        QBoxLayout* columns_ = nullptr;

        SettingsCard* desktopGroup_ = nullptr;
        ToggleSwitch* enabled_ = nullptr;
        ToggleSwitch* everyone_ = nullptr;
        ToggleSwitch* dms_ = nullptr;
        ToggleSwitch* text_ = nullptr;

        /** @brief The main switch's row, and the rows that depend on it. */
        SettingsRow* enabledRow_ = nullptr;
        QVector<SettingsRow*> subRows_;
        QLabel*    desktopNote_ = nullptr;

        SettingsCard* soundsGroup_ = nullptr;
        QVector<SettingsRow*> soundRows_;
        QLabel*    volumeLabel_ = nullptr;
        QSlider*   volume_ = nullptr;
        QLabel*    volumeValue_ = nullptr;
        QPushButton* play_ = nullptr;
        QLabel*    soundsNote_ = nullptr;

        /** @brief The call sounds: a row per group, its Play button and its switch. */
        SettingsCard* voiceGroup_ = nullptr;
        QVector<SettingsRow*> voiceRows_;
        QVector<QPushButton*> voicePlays_;
        QVector<ToggleSwitch*> voiceSwitches_;

        SettingsCard* mutedGroup_ = nullptr;
        QLabel*    mutedNote_ = nullptr;
        QWidget*   mutedRows_ = nullptr;
        QVBoxLayout* mutedLayout_ = nullptr;
        QLabel*    mutedEmpty_ = nullptr;
    };

}
