/**
 * @file HubDialogs.h
 * @brief The pop-ups of Settings › Plexus › Hubs (17g-5): New hub, Close hub, and a hosted hub's Channels; 17g-6a: a
 *        hosted hub's Hub roles, and the ban confirmation of the members panel; 17g-6d: Move hub (its owner's, from the
 *        hub's menu, and the host's operator's, from Settings).
 *
 * In-app pop-ups over the main window, as every dialog of the app; what they ask for is sent by HubSection.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/hub/HubWire.h"

#include <QDialog>
#include <QHash>
#include <QSet>
#include <QString>
#include <QVector>

class QCheckBox;
class QComboBox;
class QLabel;
class QTimer;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QVBoxLayout;

/**
 * @class HubNewDialog
 * @brief A name and a description; accepted: the hub is made here.
 */
class HubNewDialog : public QDialog {
    Q_OBJECT
public:
    explicit HubNewDialog(QWidget* parent = nullptr);

    QString name() const;
    QString description() const;

    /** @brief Says why the server refused it, under the fields, and keeps the pop-up open. */
    void showError(const QString& text);

    /** @brief The pop-up waits for the server's answer: its buttons held. */
    void setBusy(bool busy);

signals:
    /** @brief Create hub was pressed with a name. */
    void createRequested(const QString& name, const QString& description);

private:
    void refresh();

    QLineEdit* name_ = nullptr;
    QPlainTextEdit* description_ = nullptr;
    QLabel* count_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* create_ = nullptr;
    bool busy_ = false;
};

/**
 * @class HubCloseDialog
 * @brief "Close <hub>?": everything in it is deleted on every server; accepted: close it.
 */
class HubCloseDialog : public QDialog {
    Q_OBJECT
public:
    HubCloseDialog(const QString& hub, int servers, int members, QWidget* parent = nullptr);
};

/**
 * @class HubMoveDialog
 * @brief "Move <hub> to another server" (17g-6d): the server it goes to, what moving does, that servers without a link to
 *        it leave the hub, and the hub's name typed to confirm; Move hub asks for it (moveRequested).
 */
class HubMoveDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief A server the hub may move to: its fingerprint as the wire writes it and its shown name. */
    struct Target {
        QString fp;
        QString name;
    };

    HubMoveDialog(const QString& hub, const QVector<Target>& targets, QWidget* parent = nullptr);

    /** @brief The servers to pick from, as known now (the hub's servers come with its members' first page). */
    void setTargets(const QVector<Target>& targets);

    /** @return The server picked; empty for none. */
    QString target() const;

    /** @brief Says why the server refused it, under the fields, and keeps the pop-up open. */
    void showError(const QString& text);

    /** @brief The pop-up waits for the server's answer: its buttons held. */
    void setBusy(bool busy);

    /** @brief Types the hub's name and picks the server at @p index, for the UI harness. */
    void fillForTest(const QString& typed, int index);

signals:
    /** @brief Move hub was pressed with a server picked and the name typed. */
    void moveRequested(const QString& targetFp);

private:
    void refresh();

    QString hub_;
    QVector<Target> targets_;
    QComboBox* pick_ = nullptr;
    QLabel* none_ = nullptr;
    QLineEdit* confirmName_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* move_ = nullptr;
    bool busy_ = false;
};

/**
 * @class HubChannelsDialog
 * @brief A hosted hub's channels: add, rename, remove and move them, text, announcement, voice or streaming (17g-6c);
 *        the host's operator also sets a streaming channel's most streams at once (HUB_CHANNEL settings).
 */
class HubChannelsDialog : public QDialog {
    Q_OBJECT
public:
    HubChannelsDialog(const QString& hubId, const QString& hubName, QWidget* parent = nullptr);

    /** @return The hub it edits. */
    QString hubId() const { return hub_; }

    /** @brief Shows the channels as the server has them now. */
    void setChannels(const QVector<synapsys::controller::hubwire::Channel>& channels);

    /** @brief Says why the server refused the last change. */
    void showError(const QString& text);

    /** @brief The host's operator keeps it (HUB_CHANNEL): streaming channels show their most streams at once (17g-6c). */
    void setOperator(bool on);

signals:
    /** @brief A HUB_CHANNEL body to send: {hub, op, channel?, name?, type?, position?}. */
    void channelRequested(const QJsonObject& body);

private:
    void rebuild();

    QString hub_;
    bool operator_ = false;
    QVector<synapsys::controller::hubwire::Channel> channels_;
    QVBoxLayout* rows_ = nullptr;
    QLineEdit* newName_ = nullptr;
    QComboBox* newType_ = nullptr;
    QPushButton* add_ = nullptr;
    QLabel* error_ = nullptr;
};

/**
 * @class HubBanDialog
 * @brief "Ban <name@alias> from <hub>?" with "Also remove their posts in this hub"; accepted: ban (17g-6a, C2).
 */
class HubBanDialog : public QDialog {
    Q_OBJECT
public:
    HubBanDialog(const QString& address, const QString& hub, QWidget* parent = nullptr);

    /** @return Whether their posts in the hub go too. */
    bool removePosts() const;

private:
    QCheckBox* removePosts_ = nullptr;
};

/**
 * @class HubBlockDialog
 * @brief "Block <name@alias> on <server>?": what an operator block does to a hub member of a server not linked here
 *        (17g-6a E2E): their posts hidden from this server's members, and a ban from hubs this server hosts.
 */
class HubBlockDialog : public QDialog {
    Q_OBJECT
public:
    HubBlockDialog(const QString& address, const QString& server, const QString& hub, bool hostedHere, QWidget* parent = nullptr);
};

/**
 * @class HubRolesDialog
 * @brief A hosted hub's ranks for the host's operator (17g-6a, C7): the owner, admins, moderators and bans, each holder's
 *        role menu and Remove role, Unban, and a member picked by name to give a role, or (17h-fix) to remove from the hub or
 *        ban. Sends HUB_ROLES, HUB_MEMBERS (paged) and HUB_ADMIN_ROLE through HubSection.
 */
class HubRolesDialog : public QDialog {
    Q_OBJECT
public:
    HubRolesDialog(const QString& hubId, const QString& hubName, QWidget* parent = nullptr);

    /** @return The hub it keeps. */
    QString hubId() const { return hub_; }

    /** @brief Asks for the roles and the first page of members. */
    void start();

    /** @brief Asks for the next page of bans (protocol 69: bansOffset), added under those shown; the Show more button's. */
    void loadMoreBans();

    /** @brief The connection ended: nothing is on its way any more; start() again once the page is fetched anew. */
    void onConnectionEnded();

    /** @return Whether it waits to be started again after the connection came back. */
    bool isStale() const { return stale_; }

    /** @brief A hub frame: HUB_ROLES_RESPONSE, HUB_MEMBERS_RESPONSE, HUB_ADMIN_ROLE_RESPONSE, HUB_ADMIN_CHANGED. */
    void onFrame(quint32 magic, const QJsonObject& obj);

    /** @return The roles shown, for the UI harness. */
    const synapsys::controller::hubwire::Roles& roles() const { return roles_; }

    /** @return The words of every row, for the UI harness. */
    QStringList texts() const;

    /** @brief Types into the member search, for the UI harness. */
    void setSearch(const QString& text);

signals:
    /** @brief A request to send: SocketManager::sendHubRequest. */
    void request(quint32 magic, const QJsonObject& body);

private:
    void rebuild();
    void refreshPicks();

    /** @brief Sends HUB_ROLES for the bans page from @p bansOffset (0: the roles and the first page, replacing what is shown). */
    void askRoles(int bansOffset);
    void send(const QString& fp, const QString& userId, const QString& op, const QString& role = QString(), bool removePosts = false);

    /** @brief Asks before taking the picked member out of the hub, then sends HUB_ADMIN_ROLE kick (17h-fix, /plexus hub kick). */
    void confirmKick();

    /** @brief Asks before banning the picked member (HubBanDialog), then sends HUB_ADMIN_ROLE ban (17h-fix, /plexus hub ban). */
    void confirmBan();

    /** @return A member as shown: their name and name@alias (the alias from the members' servers). */
    QPair<QString, QString> nameOf(const QString& fp, const QString& userId) const;

    QString hub_;
    QString hubName_;
    synapsys::controller::hubwire::Roles roles_;
    QVector<synapsys::controller::hubwire::Card> members_;          ///< Every member fetched, for the search, in order.
    QSet<QString> memberKeys_;                                      ///< members_' keys, each once.
    QHash<QString, synapsys::controller::hubwire::Card> cards_;     ///< By memberKey(): the roles answer's cards, then members'.
    QHash<QString, QString> aliases_;                               ///< Server fp -> alias, from the first members page.
    QString ownAlias_;                                              ///< This server's alias there ("this server", fp empty).
    bool stale_ = false;
    QList<int> rolesAsked_;                                         ///< bansOffset of each HUB_ROLES on its way, in order.
    int bansNext_ = 0;                                              ///< Where the next page of bans starts (offset + page size).
    int membersAsked_ = -1;                                         ///< Offset of the page on its way; -1 for none.
    int membersTotal_ = 0;

    QVBoxLayout* rows_ = nullptr;
    QLineEdit* search_ = nullptr;
    QComboBox* pick_ = nullptr;
    QComboBox* role_ = nullptr;
    QPushButton* add_ = nullptr;
    QPushButton* kick_ = nullptr;
    QPushButton* ban_ = nullptr;
    QLabel* error_ = nullptr;
    QTimer* searchPause_ = nullptr;
};
