/**
 * @file HubsPage.h
 * @brief The Hubs tab's page of the left column: the hubs this member joined with their
 *        channels in a channel tree (each hub a category, the host's badge at its right), the ones on this server not
 *        joined yet with Join hub, and a note on where hubs are stored; voice and streaming channels with who is in
 *        their calls.
 * @author SashexSRB
 */

#pragma once

#include <QByteArray>
#include <QFrame>
#include <QHash>
#include <QModelIndex>
#include <QSet>
#include <QString>
#include <QVector>

#include "src/model/ChannelType.h"

class ChannelTreeView;
class QLabel;
class QScrollArea;
class QStandardItem;
class QStandardItemModel;
class QVBoxLayout;

/** Lists hubs and their channels; says which is chosen; asks to open a channel or to join. */
class HubsPage : public QFrame {
    Q_OBJECT
public:
    /** @brief Someone in a channel's call. */
    struct CallPerson {
        QString name;              ///< "robin", or "juno@kestrel" for another server's.
        QString letter;            ///< Whose initial while no picture is held.
        QString pictureHash;       ///< Empty for the initial.
        bool voice = true;         ///< Talking along; false: only watching a streaming channel.
    };

    /** @brief One channel of a joined hub. */
    struct Channel {
        QString id;
        QString name;
        bool announcement = false;
        int unread = 0;
        synapsys::model::ChannelType kind = synapsys::model::ChannelType::Text;   ///< For its glyph and its call.
        QVector<CallPerson> people;   ///< Voice and streaming: who is in its call now.
        bool callBlocked = false;     ///< Voice and streaming: its call cannot be joined from here; the row is off.
        QString callTip;              ///< Why, as its tooltip says ("Voice in <hub> needs <server> to relay calls.").

        bool isCall() const { return synapsys::model::holdsCalls(kind); }
    };

    /** @brief A hub as the page shows it. */
    struct Hub {
        QString key;
        QString name;
        QString host;             ///< The host's shown name.
        QByteArray hostKey;
        QString hostIcon;
        bool offline = false;     ///< Joined: the host does not answer.
        int servers = 0;          ///< Not joined: the card's line.
        int members = 0;
        bool joining = false;     ///< Not joined: a join is on its way.
        bool mayJoin = true;      ///< Not joined: this server lets its members join.
        bool mayEditChannels = false; ///< Joined: the viewer keeps its channels (hub admins and up, or the host's operator; 17g-6a).
        bool mayMove = false;     ///< Joined: the viewer owns it and no move runs: "Move hub…".
        bool mayCancelMove = false; ///< Joined: the viewer owns it and a move runs: "Cancel move".
        QVector<Channel> channels;
    };

    explicit HubsPage(QWidget* parent = nullptr);

    /** Shows the hubs. */
    void setHubs(const QString& serverName, const QVector<Hub>& joined, const QVector<Hub>& others);

    /** @brief Marks the open channel; empty for none. */
    void setChosen(const QString& hubKey, const QString& channelId);

    /** @brief A call channel's people changed: its faces again, nothing else rebuilt; false when it is not listed. */
    bool setCallPeople(const QString& hubKey, const QString& channelId, const QVector<CallPerson>& people);

    /** @brief A joined channel's unread posts, its row changed in place (finding 7). */
    void setUnread(const QString& hubKey, const QString& channelId, int count);

    /** @brief Opens a joined hub's menu at @p at (global), as a right click on its row does: Edit channels…, Leave hub. */
    void openHeaderMenu(const QString& hubKey, const QPoint& at);

signals:
    void channelClicked(const QString& hubKey, const QString& channelId);
    void joinClicked(const QString& hubKey);

    /** @brief "Leave hub" from a joined hub's menu (finding 11). */
    void leaveRequested(const QString& hubKey);

    /** @brief "Edit channels…" from a joined hub's menu. */
    void editChannelsRequested(const QString& hubKey);

    /** @brief "Move hub…" from a joined hub's menu. */
    void moveRequested(const QString& hubKey);

    /** @brief "Cancel move" from a joined hub's menu while it moves. */
    void cancelMoveRequested(const QString& hubKey);

    /** @brief A joined hub's menu opens: its ranks may be wanted. */
    void headerMenuOpened(const QString& hubKey);

protected:
    void changeEvent(QEvent* event) override;

private:
    void rebuild();

    /** @brief The joined hubs' rows, built again; folds and the chosen row kept. */
    void fillTree();

    /** @return A joined channel's item; nullptr when it is not listed. */
    QStandardItem* itemOf(const QString& hubKey, const QString& channelId) const;

    QString serverName_;
    QVector<Hub> joined_;
    QVector<Hub> others_;
    QString chosenHub_;
    QString chosenChannel_;
    QSet<QString> folded_;
    QHash<QString, QVector<CallPerson>> people_;   ///< Who is in a call channel's call, by "<hubKey>|<channel>".

    QScrollArea* scroll_ = nullptr;
    QWidget* rows_ = nullptr;
    QVBoxLayout* rowsLayout_ = nullptr;
    QLabel* joinedHeading_ = nullptr;
    ChannelTreeView* tree_ = nullptr;
    QStandardItemModel* model_ = nullptr;
    QWidget* othersBox_ = nullptr;
    QVBoxLayout* othersLayout_ = nullptr;
    QLabel* note_ = nullptr;
    QLabel* noteIcon_ = nullptr;
    bool filling_ = false;   ///< fillTree() at work: its expands and folds are not the user's.
};
