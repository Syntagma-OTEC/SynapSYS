/**
 * @file NotifyDialog.h
 * @brief A channel's or a category's notifications on this device: a mute, what it notifies of, @everyone.
 * @author SashexSRB
 */

#pragma once

#include "src/network/NotifySettings.h"

#include <QDialog>

class QButtonGroup;
class QCheckBox;
class QLabel;

/**
 * @class NotifyDialog
 * @brief Edits one place's network::NotifySettings::Settings; Done saves it, Cancel leaves it.
 */
class NotifyDialog : public QDialog {
    Q_OBJECT

public:
    /**
     * @param kind Channel or Category.
     * @param id Its id.
     * @param name Its name, shown as it is (anyone's text, never markup).
     * @param inherited What following would give: a channel's category's level, or a category's default, never Follow.
     * @param inheritedFrom Where that comes from, for the first choice's note: a category's name, or empty for the defaults.
     */
    NotifyDialog(synapsys::network::NotifySettings::Kind kind, const QString& id, const QString& name,
                 synapsys::network::NotifySettings::Level inherited, const QString& inheritedFrom, QWidget* parent = nullptr);

    /** @return The settings as chosen, the mute measured from now. */
    synapsys::network::NotifySettings::Settings chosen() const;

private:
    void refreshMuteNote();

    synapsys::network::NotifySettings::Settings start_;
    QButtonGroup* mute_ = nullptr;
    QButtonGroup* level_ = nullptr;
    QCheckBox* everyone_ = nullptr;
    QLabel* muteNote_ = nullptr;
};
