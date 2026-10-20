/**
 * @file ReflexPages.h
 * @brief The pages beside the Reflexes list and editor: test and history, notes and versions, saved values.
 * @author SashexSRB
 *
 * Each asks the ReflexController and shows its answers. What they show came
 * from the server and is drawn as plain text: member names, notes, list lines.
 */
#pragma once

#include "ReflexUi.h"

#include <QFrame>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QWidget>

#include <functional>

class QBoxLayout;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QSortFilterProxyModel;
class QStandardItemModel;
class QTableView;
class QVBoxLayout;

namespace synapsys::controller { class ReflexController; }

namespace synapsys::ui::reflexes {

    class ValueEntryDelegate;

    /** @brief Members to pick: shown name and id. */
    using MemberList = std::function<QVector<QPair<QString, QString>>()>;

    /**
     * @class HistoryList
     * @brief Runs, the newest first: when, who set it off, how it went; a run opens to say more and offer what can be done.
     */
    class HistoryList : public QWidget {
        Q_OBJECT
    public:
        explicit HistoryList(QWidget* parent = nullptr);

        void setNames(const Names& names) { names_ = names; }

        /** @brief Names reflexes by id, for a list of every reflex's runs; null for one reflex's. */
        void setReflexNames(std::function<QString(const QString&)> nameOf) { reflexName_ = std::move(nameOf); }

        void setRuns(const QJsonArray& runs);

    signals:
        void stopRequested(const QString& reflex, const QString& runId);
        void againRequested(const QString& reflex, const QString& runId);

    private:
        void rebuild();

        Names names_;
        std::function<QString(const QString&)> reflexName_;
        QJsonArray runs_;
        QString open_;
        QVBoxLayout* rows_ = nullptr;
        QLabel* empty_ = nullptr;
    };

    /**
     * @class TestPage
     * @brief "Test and history": a dry run of what the editor shows, and the reflex's last runs.
     */
    class TestPage : public QWidget {
        Q_OBJECT
    public:
        TestPage(synapsys::controller::ReflexController* controller, QWidget* parent = nullptr);

        /** @brief Opens on a reflex, as the editor has it now. */
        void open(const QString& id, const QString& name, const QJsonObject& definition, const Names& names, const MemberList& members);

    signals:
        void backRequested();

    private:
        void runTest();
        void showResults(const QJsonArray& results);

        QPointer<synapsys::controller::ReflexController> controller_;
        QString id_;
        QJsonObject definition_;
        Names names_;
        QLabel* title_ = nullptr;
        QComboBox* member_ = nullptr;
        QLabel* happened_ = nullptr;
        QWidget* optionsBox_ = nullptr;
        QVector<QPair<QString, QWidget*>> optionFields_;
        QLineEdit* text_ = nullptr;
        QVBoxLayout* results_ = nullptr;
        QLabel* summary_ = nullptr;
        HistoryList* history_ = nullptr;
    };

    /**
     * @class VersionsPage
     * @brief "Notes and versions": notes for other admins, the last twenty saves, a version compared with now.
     */
    class VersionsPage : public QWidget {
        Q_OBJECT
    public:
        VersionsPage(synapsys::controller::ReflexController* controller, QWidget* parent = nullptr);

        void open(const QString& id, const QString& name, const QString& notes, const QJsonObject& now, const Names& names);

        QString notes() const;

    signals:
        void backRequested();
        void notesChanged(const QString& notes);

        /** @brief A version to look at in the editor, unsaved. */
        void openVersion(const QJsonObject& definition);

        /** @brief A version restored: the editor opens it again from the server. */
        void restored();

    private:
        void showVersions(const QJsonArray& versions);
        void compare(int n, const QJsonObject& then);

        QPointer<synapsys::controller::ReflexController> controller_;
        QString id_;
        QJsonObject now_;
        Names names_;
        int picked_ = 0;
        int shown_ = 0;      ///< The version compared: what Open and Restore act on.
        QJsonObject pickedDefinition_;
        QLabel* title_ = nullptr;
        QPlainTextEdit* notes_ = nullptr;
        QLabel* notesCount_ = nullptr;
        QVBoxLayout* versions_ = nullptr;
        QLabel* compareTitle_ = nullptr;
        QLabel* compareMeta_ = nullptr;
        QVBoxLayout* changes_ = nullptr;
        QLabel* restoreNote_ = nullptr;
        QPushButton* openButton_ = nullptr;
        QPushButton* restoreButton_ = nullptr;
        QJsonArray list_;
    };

    /**
     * @class ValuesPage
     * @brief "Saved values": what reflexes remember, and each value's members, changed by hand.
     */
    class ValuesPage : public QWidget {
        Q_OBJECT
    public:
        ValuesPage(synapsys::controller::ReflexController* controller, QWidget* parent = nullptr);

        void setNames(const Names& names) { names_ = names; }
        void setMembers(const MemberList& members) { members_ = members; }

        /** @brief Asks for the values again: the page was opened. */
        void refresh();

        /** @return The values as last heard, for the editor. */
        QVector<SavedValueInfo> infos() const;

    signals:
        void valuesChanged();

    private:
        void showValues(const QJsonArray& values, int limit);
        void showEntries(const QString& id, const QJsonArray& entries);
        void newValue();

        /** @brief Asks for a new number for one entry of the table. */
        void changeEntry(const QModelIndex& row);

        /** @brief Puts one entry of the table back to where it starts. */
        void resetEntry(const QModelIndex& row);

    protected:
        /** @brief Enter changes and Delete resets the row picked; the pointer leaving unlights its buttons. */
        bool eventFilter(QObject* watched, QEvent* event) override;

        /** @brief The list over the value picked, and the search under its name, when narrow. */
        void resizeEvent(QResizeEvent* event) override;

    public:
        /** @return No wider than it gets with its parts one under another, so a narrow window gets it there. */
        QSize minimumSizeHint() const override;

    protected:

    private:
        /** @brief Side by side, or one under the other, for the width there is. */
        void fitToWidth();

        QBoxLayout* topRow_ = nullptr;
        QBoxLayout* bodyRow_ = nullptr;
        QBoxLayout* headRow_ = nullptr;
        QWidget* listBox_ = nullptr;
        bool narrow_ = false;

        QPointer<synapsys::controller::ReflexController> controller_;
        Names names_;
        MemberList members_;
        QJsonArray values_;
        QJsonArray entries_;
        QString picked_;
        QVBoxLayout* cards_ = nullptr;
        QLabel* count_ = nullptr;
        QLabel* valueTitle_ = nullptr;
        QLabel* valueLine_ = nullptr;
        QLineEdit* search_ = nullptr;
        QVBoxLayout* rows_ = nullptr;
        QLabel* error_ = nullptr;
        QPushButton* delete_ = nullptr;

        /** @brief The server list's lines, or a word that there are none; hidden while the table shows. */
        QScrollArea* rowsScroll_ = nullptr;

        /**
         * @brief Who holds a value, and how much: one row each, drawn as the view scrolls.
         *
         * A per-member value can hold every member of the server; a widget
         * per row was thousands of them, built again on every keystroke.
         */
        QTableView* table_ = nullptr;
        QStandardItemModel* entryModel_ = nullptr;
        QSortFilterProxyModel* found_ = nullptr;

        /** @brief The headings over the table, as the old rows had them. */
        QFrame* tableHead_ = nullptr;
        QLabel* firstHeading_ = nullptr;

        /** @brief Paints the rows and their Change and Reset buttons. */
        ValueEntryDelegate* entryDelegate_ = nullptr;

        /** @brief Whether the value shown holds numbers; lists are only reset. */
        bool numberShown_ = false;
    };
}
