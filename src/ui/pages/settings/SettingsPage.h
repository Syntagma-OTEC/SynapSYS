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

#include "src/ui/base/widgets/BusyOverlay.h"
#include "src/ui/shell/Page.h"

#include <QPointer>
#include <QVector>

class QBoxLayout;
class QButtonGroup;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QTimer;
class QToolButton;
class QVBoxLayout;

namespace synapsys::ui {

    class SettingsSection;

    class PageShade;

    /** @brief A page whose body is one of several sections, picked from its navigation column. */
    class SettingsPage : public Page {
        Q_OBJECT
    public:
        /** @brief Builds the page with no sections yet. */
        explicit SettingsPage(const QString& key, Scope scope = Scope::Session, QWidget* parent = nullptr);

        /** @brief Puts a header over the search field, such as whose settings these are. */
        void setNavHeader(QWidget* header);

        /** @brief Adds a heading over the sections added after it; @p key is translated in the page's context, now and on a language switch. */
        void addHeading(const char* key);

        /** @brief Adds a section, listed under the last heading. @return Its number, for setSectionTitle() and setCurrentSection(). */
        int addSection(QWidget* content, const char* key, const QString& icon = {}, const char* introKey = nullptr);

        /** @brief Sets the line under the title that says what a section is for. @p text: The line, already translated; empty for none. */
        void setSectionIntro(int section, const QString& text);

        /** @brief Lets a section's column take all the room beside the list instead of two thirds of it. */
        void setSectionWide(int section);

        /** @brief Says the search field, the headings, the titles and the intros again in the current language; each SettingsSection retranslates. */
        void retranslateNav();

        /** @return Whether any SettingsSection holds edits not saved yet. */
        bool hasUnsavedChanges() const;

        /** @brief Tells every SettingsSection the connection ended. */
        void onConnectionEnded();

        /** @brief Puts a row's panes one under the other while the sections are narrower than @p below. */
        void stackWhenNarrow(QBoxLayout* row, int below, int paneHeight = 240);

        /** @brief Adds a line across the list, between what is above it and below. */
        void addSeparator();

        /** @brief Adds a button to the list that does something instead of showing a section. */
        QPushButton* addAction(const QString& text, bool destructive = false);

        /** @brief Renames a section, in the list and in the heading if it is shown. */
        void setSectionTitle(int section, const QString& title);

        /** @brief Shows or hides a section's entry, as when the permission it needs comes or goes. */
        void setSectionVisible(int section, bool visible);

        /** @brief Whether a section is listed. @return false once hidden with setSectionVisible(). */
        bool isSectionVisible(int section) const;

        /** @return Whether any section is listed. */
        bool hasVisibleSection() const;

        /** @return The number of the section shown; -1 before there is any. */
        int currentSection() const { return current_; }

        /** @brief Shows a section, as clicking it in the list does. */
        void setCurrentSection(int section);

        /** @brief The page itself takes the focus on opening, not the first entry of its list. @return The page. */
        QWidget* initialFocus() override { return this; }

    protected:
        /** @brief Folds the list away behind a button by the title in a narrow window, or brings it back. */
        void resizeEvent(QResizeEvent* event) override;

        /** @brief Esc closes the folded list while it is open, before it closes the page. */
        void keyPressEvent(QKeyEvent* event) override;

        /** @brief Refits the sections when their width changes, and follows a stacked pane's contents. */
        bool eventFilter(QObject* watched, QEvent* event) override;

    signals:
        /** @brief Another section is shown. */
        void currentSectionChanged(int section);

    private:
        /** @brief Folds the list away under a width, or puts it back beside the sections. */
        void fitToWidth();

        /** @brief Opens the folded list over the page, or closes it. */
        void openList(bool open);

        /** @brief Labels over their fields, and panes one under the other, for the sections' width. */
        void fitSections();

        /** @brief Lists only the sections whose words hold every word searched for. */
        void filterSections(const QString& text);

        /** @brief Shows the first section found, scrolled to the first thing in it that matched, lit up for a moment. */
        void openFirstFound();

        /** @brief Whether a widget's own words hold every word searched for. */
        static bool matches(const QWidget* widget, const QStringList& words);

        /** @return A widget's own words as plain text: a label's, a button's, a field's placeholder, a box's title. */
        static QString searchableText(const QWidget* widget);

        /** @brief A row of panes that stacks, and the width it stacks under. */
        struct StackingRow {
            QPointer<QBoxLayout> row;
            int below = 0;
            int paneHeight = 0;
        };
        QVector<StackingRow> stacking_;
        bool formsWrapped_ = false;

        /** @brief The list down the left side, and what scrolls it in a short window. */
        QWidget* nav_ = nullptr;
        QScrollArea* navScroll_ = nullptr;

        /** @brief The list folded away: the button by the title that opens it, and the shade behind it. */
        QToolButton* listButton_ = nullptr;
        PageShade* shade_ = nullptr;
        bool listFolded_ = false;
        bool listOpen_ = false;

        /** @brief The list's layout. */
        QVBoxLayout* navLayout_ = nullptr;

        /** @brief The sections, one shown at a time. */
        QStackedWidget* stack_ = nullptr;

        /** @brief Keeps one section's entry chosen. */
        QButtonGroup* entries_ = nullptr;

        /** @brief Each heading, by number. */
        QVector<QLabel*> headings_;

        /** @brief Each section's heading, by number; -1 for none. */
        QVector<int> headingOf_;

        /** @brief Each section's column and the title at its top, by number. */
        QVector<QWidget*> columns_;
        QVector<QLabel*> sectionHeadings_;

        /** @brief Each section's line under the title, by number. */
        QVector<QLabel*> intros_;

        /** @brief The field at the top of the list that finds a setting by its words. */
        QLineEdit* search_ = nullptr;

        /** @brief The column the search field and the list are in, for setNavHeader(). */
        QVBoxLayout* navSideLayout_ = nullptr;

        /** @brief The words searched for, lower case; empty when the whole list shows. */
        QStringList searchWords_;

        /**
         * @brief Each section's words, one entry per widget that has any, read once when a search starts.
         *
         * Typing then only compares strings, instead of walking every
         * section's widgets again for each key; empty while nothing is searched.
         */
        QVector<QStringList> searchTexts_;

        /** @brief Waits for a pause in the typing before searching. */
        QTimer* searchDelay_ = nullptr;

        /** @brief Each section's entry in the list, by number. */
        QVector<QPushButton*> sections_;

        /** @brief Each section's name, by number. */
        QVector<QString> titles_;

        /** @brief Whether each section is listed, by number. */
        QVector<bool> listed_;

        /** @brief See currentSection(). */
        int current_ = -1;

        /** @brief Each heading's key, by number. */
        QVector<const char*> headingKeys_;

        /** @brief What each section is retranslated and asked from, by number. */
        struct SectionKeys {
            const char* title = nullptr;
            const char* intro = nullptr;
            SettingsSection* part = nullptr;
        };
        QVector<SectionKeys> keys_;

        /** @return @p key in the page's own context. */
        QString pageText(const char* key) const;

        /** @brief Sets a section's intro: its own words, or its intro key's. */
        void refreshIntro(int section);
    };

}
