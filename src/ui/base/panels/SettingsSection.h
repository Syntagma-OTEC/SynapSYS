/**
 * @file SettingsSection.h
 * @brief What every settings page asks of each of its sections, so none can be left out.
 * @author SashexSRB
 */

#pragma once

#include <QWidget>

namespace synapsys::ui {

    /** @brief A settings page's section; the page calls these on every one it holds, a section overrides what it needs. */
    class SettingsSection : public QWidget {
        Q_OBJECT

    public:
        using QWidget::QWidget;

        /** @brief Says its words again in the current language. */
        virtual void retranslate() {}

        /** @return Whether it holds edits not saved yet, which closing the page would drop. */
        virtual bool hasUnsavedChanges() const { return false; }

        /** @brief Drops what it waited for from the connection that ended. */
        virtual void onConnectionEnded() {}

        /** @return The line under its title in its own words; empty for the page's or none. */
        virtual QString intro() const { return {}; }
    };
}
