/**
 * @file LimitsSection.h
 * @brief The server settings section for the limits an administrator can change, such as how many emoji there may be.
 * @author SashexSRB
 *
 * Each limit is a number in a range the server gives, beside the default
 * its .env sets. The changed ones are sent together from one save bar; the
 * server keeps each at once, for this run and the next ones, and everyone is
 * told the new value.
 */

#pragma once

#include "src/ui/base/panels/SettingsSection.h"

#include <QHash>
#include <QJsonObject>

class QLabel;
class QLineEdit;
class QVBoxLayout;
class ToggleSwitch;

namespace synapsys::ui {
    class SaveBar;
    class SettingsCard;
}

/**
 * @class LimitsSection
 * @brief One row per server setting: what it is, its default, and a number; one save bar for all of them.
 */
class LimitsSection : public synapsys::ui::SettingsSection {
    Q_OBJECT
public:
    QString intro() const override { return tr("label.limitsIntro"); }

    /**
     * @brief Builds the section, waiting for the server's settings.
     * @param parent Parent widget.
     */
    explicit LimitsSection(QWidget* parent = nullptr);

    /**
     * @brief Shows the settings the server sent, keeping what the user is still changing.
     * @param settings Name to {value, min, max, default}.
     */
    void onSettings(const QJsonObject& settings);

    /**
     * @brief Shows why a change was refused.
     * @param error The translated reason.
     */
    void onRefused(const QString& error);

    /**
     * @brief The connection ended: values sent get no answer, so Save is let go again.
     *
     * What was typed stays in its fields; saving it again sends it again.
     */
    void onConnectionEnded() override;

    /** @return Whether a value differs from the saved one, for leaving the page. */
    bool hasUnsavedChanges() const override;

    /** @brief Whether the user is the owner: what lets reflexes make channels is theirs alone to change. */
    void setOwner(bool owner);

signals:
    /** @brief The section is shown and wants the settings. */
    void requestSettings();

    /**
     * @brief The user saved a setting.
     * @param name The setting.
     * @param value Its new value.
     */
    void requestSettingUpdate(const QString& name, int value);

protected:
    /** @brief Asks for the settings each time the section comes into view. */
    void showEvent(QShowEvent* event) override;

private:
    /**
     * @brief Builds the rows again, for settings that are not the ones shown.
     * @param settings Name to {value, min, max, default}.
     */
    void rebuild(const QJsonObject& settings);

    /** @brief Sends each changed setting. */
    void save();

    /** @brief Puts the last saved values back. */
    void discard();

    /** @brief Shows the save bar while a value differs from the saved one. */
    void refreshDirty();

    /**
     * @brief Says why a change did not go through, inside the card; nothing hides it.
     * @param text The words, from the server; empty for none.
     */
    void setStatus(const QString& text);

    synapsys::ui::SettingsCard* card_ = nullptr;
    QWidget* rows_ = nullptr;
    QVBoxLayout* rowsLayout_ = nullptr;

    // The channels reflexes make: a switch and three numbers, the owner's alone.
    synapsys::ui::SettingsCard* reflexCard_ = nullptr;
    QWidget* reflexRows_ = nullptr;
    QVBoxLayout* reflexRowsLayout_ = nullptr;
    ToggleSwitch* reflexSwitch_ = nullptr;
    bool owner_ = false;
    QLabel* status_ = nullptr;
    synapsys::ui::SaveBar* bar_ = nullptr;

    /** @brief Each setting's field, the value the server last said, and the values sent and not yet confirmed. */
    QHash<QString, QLineEdit*> boxes_;
    QHash<QString, int> saved_;
    QHash<QString, int> pending_;

    /** @brief A refusal came: the next settings answer, asked for after it, settles everything sent. */
    bool settleOnNextAnswer_ = false;
};
