/**
 * @file PrivacySection.h
 * @brief User Settings › Privacy: the account's Apoptosis Code, the people it blocked, and how their messages show.
 * @author SashexSRB
 */
#pragma once

#include "src/ui/base/panels/SettingsSection.h"

#include <QJsonObject>

#include <functional>

class QButtonGroup;
class QComboBox;
class ToggleSwitch;
class QFrame;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

namespace synapsys::controller { class DataDownload; }

namespace synapsys::ui {
    class Chip;
    class SettingsCard;
    class SettingsRow;

    /** @brief The blocked list, with search and Unblock, the placeholder-or-hidden choice, and what a block does. */
    class PrivacySection : public SettingsSection {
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
        void retranslate() override;

        /** @brief Shows the account's Apoptosis Code as the server last said, and whether the server arms it. */
        void setApoptosis(const QJsonObject& state, bool armed);

        /** @brief Shows the app lock's settings for this account on this device. */
        void setAppLock(bool on, int minutes);

        /** @brief Puts a card after the app lock's, before the blocked list. */
        void insertCard(QWidget* card);

        /** @brief Shows how @p download stands in Your data, now and as it goes on. */
        void setDataDownload(const controller::DataDownload* download);

    signals:
        /** @brief Unblock was clicked on a row. */
        void unblockRequested(quint64 userId);

        /** @brief "Choose…": the holder wants a code of their own. */
        void ownCodeRequested();

        /** @brief "Get a new code": a new generated one. */
        void newCodeRequested();

        /** @brief "Remove" on the extra sign-in a used code left. */
        void removeExtraRequested();

        /** @brief The app lock was switched, or its idle time chosen. */
        void appLockChanged(bool on, int minutes);

        /** @brief "Download my data", to be saved at @p path. */
        void dataDownloadRequested(const QString& path);

    private:
        /** @brief Lists the blocked people the search matches, the first page of them. */
        void rebuildList();

        /** @brief Adds one row to the list. */
        void addRow(quint64 userId, const Person& person, qint64 blockedAtMs);

        /** @brief The Apoptosis Code's rows, for the state last set. */
        void refreshApoptosis();

        /** @brief The app lock's card, in the current language. */
        void retranslateLock();

        Lookup lookup_;
        int shownLimit_;

        QJsonObject apoptosis_;
        bool armed_ = false;
        QFrame* apoptosisAdvice_ = nullptr;
        QLabel* apoptosisAdviceText_ = nullptr;
        SettingsCard* apoptosisGroup_ = nullptr;
        Chip* armedChip_ = nullptr;
        SettingsRow* armedRow_ = nullptr;
        SettingsRow* ownRow_ = nullptr;
        SettingsRow* newRow_ = nullptr;
        SettingsRow* extraRow_ = nullptr;
        QPushButton* chooseOwn_ = nullptr;
        QPushButton* getNew_ = nullptr;
        QPushButton* removeExtra_ = nullptr;

        SettingsCard* lockGroup_ = nullptr;
        SettingsRow* lockRow_ = nullptr;
        SettingsRow* lockAfterRow_ = nullptr;
        ToggleSwitch* lockSwitch_ = nullptr;
        QComboBox* lockAfter_ = nullptr;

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

        /** @brief The personal notes kept on this device: how much, and a way to delete all of it. */
        SettingsCard* notesGroup_ = nullptr;
        SettingsRow* notesRow_ = nullptr;
        QPushButton* deleteNotes_ = nullptr;
        void refreshNotes();

        /** @brief A copy of the account's data: the button and how the last one went. */
        SettingsCard* dataGroup_ = nullptr;
        SettingsRow* dataRow_ = nullptr;
        QLabel* dataNote_ = nullptr;
        QPushButton* downloadData_ = nullptr;
        const controller::DataDownload* download_ = nullptr;
        void refreshData();
    };
}
