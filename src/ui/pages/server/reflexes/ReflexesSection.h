/**
 * @file ReflexesSection.h
 * @brief Server Settings › Reflexes: the server's reflexes, and the editor for one.
 * @author SashexSRB
 *
 * Shown to whoever may manage reflexes. The list says what each does, when
 * it last ran and why one is paused; a click opens it in the editor. Every
 * change goes to the server, which checks it against the one making it.
 */
#pragma once

#include "src/model/ChannelType.h"

#include "ReflexPages.h"
#include "ReflexUi.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QWidget>

class QBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QStandardItemModel;
class QVBoxLayout;
class ReflexEditor;
namespace synapsys::controller { class ReflexController; }

namespace synapsys::session { class ClientSession; }

class ReflexesSection : public QWidget {
    Q_OBJECT
public:
    ReflexesSection(QStandardItemModel* channels, synapsys::session::ClientSession* session, QWidget* parent = nullptr);

    /** @brief How members are named: who saved a reflex. */
    void setMemberNames(std::function<QString(quint64)> nameOf);

    /** @brief Every member, to pick from in a test: shown name and id. */
    void setMemberList(synapsys::ui::reflexes::MemberList members) { members_ = std::move(members); }

    /** @brief The controller its pages ask: the test, versions, saved values and history pages are made with it. */
    void setController(synapsys::controller::ReflexController* controller);

    /** @return Whether leaving now would lose changes made in the editor. */
    bool hasUnsavedChanges() const;

    /** @return What reflexes are, in a line: the page's intro, under its title. */
    static QString introText();

public slots:
    void onList(const QJsonArray& reflexes, bool pausedAll, int limit);
    void onReflex(const QString& id, const QJsonObject& definition, const QJsonObject& summary);
    void onReflexFailed(const QString& id, const QString& error);
    void onSaved(const QString& id, const QString& ref);
    void onSaveFailed(const QString& error, const QJsonObject& details, const QString& ref);
    void onEnableRefused(const QString& id, const QString& error, const QJsonObject& details);
    void onRemoved(const QString& id);
    void onActionFailed(const QString& error);

    /** @brief The connection ended: a save on its way gets no answer, so the editor is let go again. */
    void onConnectionEnded();

signals:
    void requestList();
    void requestReflex(const QString& id);
    void requestSave(const QString& id, const QJsonObject& definition, bool enabled, const QString& picture, bool confirmEveryone);
    void requestRemove(const QString& id);
    void requestEnable(const QString& id, bool enabled, bool confirmEveryone);
    void requestPauseAll(bool paused);

protected:
    void showEvent(QShowEvent* event) override;

private:
    QWidget* buildList();

    /** @brief The rows anew, for the search and the filter as they are. */
    void showRows();

    /** @brief Shows the rows the search and the filter chip let through; builds nothing. */
    void filterRows();

    /**
     * @brief Channels from the channel tree that the user sees.
     * @param chat Only those with a composer, where a command can be used; else those shown as their messages.
     */
    QVector<QPair<QString, quint64>> textChannels(bool chat = false) const;

    /** @return The channels of one kind the user sees: calendars, lists, forums. */
    QVector<QPair<QString, quint64>> channelsOf(synapsys::model::ChannelType type) const;

    /** @return Every category, for where a Create channel step makes its channels. */
    QVector<QPair<QString, quint64>> categories() const;

    /** @brief Names for sentences about reflexes. */
    synapsys::ui::reflexes::Names names() const;

    /** @brief Opens the editor on a reflex there is, once it has arrived. */
    void openReflex(const QString& id);

    /** @brief Back to the list. */
    void showList();

    /** @brief One of the tabs: the reflexes, the saved values, or every reflex's history. */
    void showTab(int tab);

    /** @brief The editor told what saved values there are, the channels and the names. */
    void prepareEditor();

    QPointer<synapsys::controller::ReflexController> controller_;
    synapsys::ui::reflexes::MemberList members_;
    QWidget* browse_ = nullptr;
    QStackedWidget* tabs_ = nullptr;
    QVector<QPushButton*> tabButtons_;
    synapsys::ui::reflexes::ValuesPage* valuesPage_ = nullptr;
    synapsys::ui::reflexes::HistoryList* allHistory_ = nullptr;
    synapsys::ui::reflexes::TestPage* testPage_ = nullptr;
    synapsys::ui::reflexes::VersionsPage* versionsPage_ = nullptr;
    QPushButton* schedulesChip_ = nullptr;

    QPointer<QStandardItemModel> channels_;
    QPointer<synapsys::session::ClientSession> session_;
    std::function<QString(quint64)> memberName_;

    QJsonArray reflexes_;
    bool pausedAll_ = false;
    int limit_ = 50;
    QString opening_;           ///< The reflex asked for, to open when it arrives.

    QStackedWidget* pages_ = nullptr;
    QWidget* listPage_ = nullptr;
    ReflexEditor* editor_ = nullptr;
    QPushButton* pauseAll_ = nullptr;
    QLabel* pausedBanner_ = nullptr;
    QLineEdit* search_ = nullptr;
    QPushButton* allChip_ = nullptr;
    QPushButton* eventsChip_ = nullptr;
    QPushButton* commandsChip_ = nullptr;
    QPushButton* actionsChip_ = nullptr;
    QWidget* rows_ = nullptr;

    /** @brief A row built by showRows(), with what filterRows() reads; rebuilt only when the list is. */
    struct ListedRow {
        QPointer<QWidget> row;
        QString name;
        QString what;
        QString kind;
    };
    QVector<ListedRow> listed_;

    QLabel* empty_ = nullptr;
    QLabel* count_ = nullptr;
    QLabel* error_ = nullptr;
};
