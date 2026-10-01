/**
 * @file SettingsPage.h
 * @brief A page of several sections, chosen from a list down its left side.
 * @author SashexSRB
 *
 * Settings come in more parts than fit on one screen. Each part is a section
 * of its own, listed by name on the page's left panel under headings that
 * group them, with the page's heading saying which one is shown. The page
 * takes the whole width of the window, the list against its left edge. Each
 * section scrolls by itself when it is taller than the window. Below the
 * sections the list can end in actions, like disconnecting, that are buttons
 * rather than places to go.
 */

#pragma once

#include "Page.h"

#include <QVector>

class QButtonGroup;
class QLabel;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;

namespace synapsys::ui {

    /**
     * @class SettingsPage
     * @brief A page whose body is one of several sections, picked from its navigation column.
     */
    class SettingsPage : public Page {
        Q_OBJECT
    public:
        /**
         * @brief Builds the page with no sections yet.
         * @param key What it is; see Page::key().
         * @param scope What it belongs to; see Page::scope().
         * @param parent Parent widget.
         */
        explicit SettingsPage(const QString& key, Scope scope = Scope::Session, QWidget* parent = nullptr);

        /**
         * @brief Adds a heading over the sections added after it.
         * @param text The heading, already translated.
         * @return Its number, for setHeadingText().
         */
        int addHeading(const QString& text);

        /**
         * @brief Adds a section, listed under the last heading.
         *
         * The first one added is shown first.
         *
         * @param content What it shows; the page takes ownership of it.
         * @param title Its name in the list and its heading when shown, already translated.
         * @return Its number, for setSectionTitle() and setCurrentSection().
         */
        int addSection(QWidget* content, const QString& title);

        /** @brief Adds a line across the list, between what is above it and below. */
        void addSeparator();

        /**
         * @brief Adds a button to the list that does something instead of showing a section.
         * @param text What it says, already translated.
         * @param destructive true to draw it as something that cannot be taken back.
         * @return The button, owned by the page; connect to its clicked().
         */
        QPushButton* addAction(const QString& text, bool destructive = false);

        /**
         * @brief Renames a heading, as after a language switch.
         * @param heading Its number, from addHeading().
         * @param text The heading.
         */
        void setHeadingText(int heading, const QString& text);

        /**
         * @brief Renames a section, in the list and in the heading if it is shown.
         * @param section Its number, from addSection().
         * @param title The name.
         */
        void setSectionTitle(int section, const QString& title);

        /**
         * @brief Shows or hides a section's entry, as when the permission it needs comes or goes.
         *
         * Hiding the section shown shows the first one still listed instead.
         *
         * @param section Its number, from addSection().
         * @param visible false to take it off the list.
         */
        void setSectionVisible(int section, bool visible);

        /**
         * @brief Whether a section is listed.
         * @param section Its number, from addSection().
         * @return false once hidden with setSectionVisible().
         */
        bool isSectionVisible(int section) const;

        /** @return Whether any section is listed. */
        bool hasVisibleSection() const;

        /** @return The number of the section shown; -1 before there is any. */
        int currentSection() const { return current_; }

        /**
         * @brief Shows a section, as clicking it in the list does.
         * @param section Its number, from addSection().
         */
        void setCurrentSection(int section);

        /**
         * @brief The page itself takes the focus on opening, not the first entry of its list.
         * @return The page.
         */
        QWidget* initialFocus() override { return this; }

    signals:
        /**
         * @brief Another section is shown.
         * @param section Its number.
         */
        void currentSectionChanged(int section);

    private:
        /** @brief The list down the left side. */
        QWidget* nav_ = nullptr;

        /** @brief The list's layout. */
        QVBoxLayout* navLayout_ = nullptr;

        /** @brief The sections, one shown at a time. */
        QStackedWidget* stack_ = nullptr;

        /** @brief Keeps one section's entry chosen. */
        QButtonGroup* entries_ = nullptr;

        /** @brief Each heading, by number. */
        QVector<QLabel*> headings_;

        /** @brief Each section's entry in the list, by number. */
        QVector<QPushButton*> sections_;

        /** @brief Each section's name, by number. */
        QVector<QString> titles_;

        /** @brief Whether each section is listed, by number. */
        QVector<bool> listed_;

        /** @brief See currentSection(). */
        int current_ = -1;
    };

}
