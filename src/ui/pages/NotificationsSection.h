/**
 * @file NotificationsSection.h
 * @brief User Settings › Notifications: desktop notifications, sounds, and everything muted or set apart.
 * @author SashexSRB
 */

#pragma once

#include "src/network/NotifySettings.h"

#include <QWidget>

#include <functional>

class QBoxLayout;
class QCheckBox;
class QGroupBox;
class QLabel;
class QPushButton;
class QSlider;
class QVBoxLayout;

namespace synapsys::ui {

    /**
     * @class NotificationsSection
     * @brief The Notifications page of the user settings; all of it kept on this device.
     */
    class NotificationsSection : public QWidget {
        Q_OBJECT

    public:
        /** @brief What a place is called: "#name", a category's name, a person's; empty when it is not known here. */
        using Names = std::function<QString(network::NotifySettings::Kind kind, const QString& id)>;

        explicit NotificationsSection(QWidget* parent = nullptr);

        /** @brief Where the muted list finds names; rebuilds it. */
        void setNames(Names names);

        /** @brief The two columns (settings, muted list), for the page to stack when narrow. */
        QBoxLayout* columns() const { return columns_; }

        void retranslate();

    private:
        void rebuildMuted();
        void addMutedRow(const network::NotifySettings::Entry& entry);
        QString detailOf(const network::NotifySettings::Entry& entry) const;

        Names names_;
        QBoxLayout* columns_ = nullptr;

        QGroupBox* desktopGroup_ = nullptr;
        QCheckBox* enabled_ = nullptr;
        QCheckBox* everyone_ = nullptr;
        QCheckBox* dms_ = nullptr;
        QCheckBox* text_ = nullptr;
        QLabel*    desktopNote_ = nullptr;

        QGroupBox* soundsGroup_ = nullptr;
        QVector<QCheckBox*> sounds_;
        QVector<QLabel*> soundNotes_;
        QLabel*    volumeLabel_ = nullptr;
        QSlider*   volume_ = nullptr;
        QLabel*    volumeValue_ = nullptr;
        QPushButton* play_ = nullptr;
        QLabel*    soundsNote_ = nullptr;

        QGroupBox* mutedGroup_ = nullptr;
        QLabel*    mutedNote_ = nullptr;
        QWidget*   mutedRows_ = nullptr;
        QVBoxLayout* mutedLayout_ = nullptr;
        QLabel*    mutedEmpty_ = nullptr;
    };

}
