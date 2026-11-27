/**
 * @file NotifyDialog.h
 * @brief A channel's or a category's notifications on this device: a mute, what it notifies of, @everyone.
 * @author SashexSRB
 */

#pragma once

#include "src/store/NotifySettings.h"

#include <QDialog>

class QButtonGroup;
class QCheckBox;
class QLabel;

/** @brief Edits one place's network::NotifySettings::Settings; Done saves it, Cancel leaves it. */
class NotifyDialog : public QDialog {
    Q_OBJECT

public:
    /** @brief @p inherited: What following would give: a channel's category's level, or a category's default, never Follow. */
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
