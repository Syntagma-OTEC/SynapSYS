/**
 * @file PrivacySection.h
 * @brief User Settings › Privacy: the people this account blocked, and how their messages show.
 * @author SashexSRB
 */
#pragma once

#include <QWidget>

#include <functional>

class QButtonGroup;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

namespace synapsys::ui {
    class SettingsCard;

    /**
     * @class PrivacySection
     * @brief The blocked list, with search and Unblock, the placeholder-or-hidden choice, and what a block does.
     *
     * The list is the server's, as BlockedUsers holds it, and follows it as it
     * changes on any device; names and pictures come from the member list.
     */
    class PrivacySection : public QWidget {
        Q_OBJECT

    public:
        /** @brief Who someone is, as the member list knows them. */
        struct Person {
            QString shownName;    ///< What they are shown as; empty for someone not in the list.
            QString username;     ///< Their username; empty for someone not in the list.
            QString avatarBase64; ///< Their picture, or empty.
        };

        /** @brief Finds a member by id. */
        using Lookup = std::function<Person(quint64 userId)>;

        explicit PrivacySection(QWidget* parent = nullptr);

        /** @brief Sets where names and pictures come from, and shows the list with them. */
        void setLookup(Lookup lookup);

        /** @brief Says everything again in the current language. */
        void retranslate();

    signals:
        /** @brief Unblock was clicked on a row. */
        void unblockRequested(quint64 userId);

    private:
        /** @brief Lists the blocked people the search matches, the first page of them. */
        void rebuildList();

        /** @brief Adds one row to the list. */
        void addRow(quint64 userId, const Person& person, qint64 blockedAtMs);

        Lookup lookup_;
        int shownLimit_;

        SettingsCard* blockedGroup_ = nullptr;
        QLabel* blockedNote_ = nullptr;
        QLineEdit* search_ = nullptr;
        QWidget* rows_ = nullptr;
        QVBoxLayout* rowsLayout_ = nullptr;
        QLabel* empty_ = nullptr;
        QPushButton* more_ = nullptr;
        QLabel* unblockNote_ = nullptr;

        SettingsCard* displayGroup_ = nullptr;
        QButtonGroup* displayChoice_ = nullptr;
        QLabel* placeholderTitle_ = nullptr;
        QLabel* placeholderText_ = nullptr;
        QLabel* hiddenTitle_ = nullptr;
        QLabel* hiddenText_ = nullptr;

        SettingsCard* aboutGroup_ = nullptr;
        QLabel* about_ = nullptr;
    };
}
