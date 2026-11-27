/**
 * @file SecuritySection.h
 * @brief Server Settings › Security: whether the Apoptosis Codes are armed, and how data is stored.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/panels/SettingsSection.h"

namespace synapsys::ui {
    class Chip;
    class SettingsRow;
}

class SecuritySection : public synapsys::ui::SettingsSection {
    Q_OBJECT
public:
    /** @brief Builds the two cards, with the codes shown as off until told otherwise. */
    explicit SecuritySection(QWidget* parent = nullptr);

    /** @brief Whether the server said at connect that its Apoptosis Codes are armed. */
    void setCodesArmed(bool armed);

private:
    /** @brief The status row's words and chip, for the state known now. */
    void refreshStatus();

    synapsys::ui::SettingsRow* statusRow_ = nullptr;
    synapsys::ui::Chip* statusChip_ = nullptr;
    bool armed_ = false;
};
