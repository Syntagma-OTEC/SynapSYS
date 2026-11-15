/**
 * @file HubList.h
 * @brief The Hubs tab's page of the left column (17g-5, board HubSidebar): the hubs this member joined with their
 *        channels, the ones on this server not joined yet with Join hub, and a note on where hubs are stored.
 * @author SashexSRB
 */

#pragma once

#include <QByteArray>
#include <QFrame>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QVector>

class QAbstractButton;
class QLabel;
class QScrollArea;
class QVBoxLayout;

/**
 * @class HubList
 * @brief Lists hubs and their channels; says which is chosen; asks to open a channel or to join.
 */
class HubList : public QFrame {
    Q_OBJECT
public:
    /** @brief One channel of a joined hub. */
    struct Channel {
        QString id;
        QString name;
        bool announcement = false;
        int unread = 0;
    };

    /** @brief A hub as a row shows it. */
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
        QVector<Channel> channels;
    };

    explicit HubList(QWidget* parent = nullptr);

    /**
     * @brief Shows the hubs.
     * @param serverName This server's name ("ON <SERVER> · NOT JOINED", the note).
     * @param joined Joined hubs, in order.
     * @param others Hubs on this server not joined.
     */
    void setHubs(const QString& serverName, const QVector<Hub>& joined, const QVector<Hub>& others);

    /** @brief Marks the open channel; empty for none. */
    void setChosen(const QString& hubKey, const QString& channelId);

    /** @brief A joined channel's unread count, its row changed in place (finding 7). */
    void setUnread(const QString& hubKey, const QString& channelId, int count);

    /** @brief Opens a joined hub's header menu at @p at (global), as a right click does: Edit channels…, Leave hub. */
    void openHeaderMenu(const QString& hubKey, const QPoint& at);

    /** @return The words of every row, for the UI harness. */
    QStringList texts() const;

signals:
    void channelClicked(const QString& hubKey, const QString& channelId);
    void joinClicked(const QString& hubKey);

    /** @brief "Leave hub" from a joined hub's header menu (finding 11). */
    void leaveRequested(const QString& hubKey);

    /** @brief "Edit channels…" from a joined hub's header menu (17g-6a, C6). */
    void editChannelsRequested(const QString& hubKey);

    /** @brief A joined hub's header menu opens: its ranks may be wanted (17g-6a). */
    void headerMenuOpened(const QString& hubKey);

protected:
    void changeEvent(QEvent* event) override;

private:
    void rebuild();

    QString serverName_;
    QVector<Hub> joined_;
    QVector<Hub> others_;
    QString chosenHub_;
    QString chosenChannel_;
    QSet<QString> folded_;
    QHash<QString, QPointer<QAbstractButton>> channelRows_;   ///< By channelKey-like "<hubKey>|<channel>".

    QScrollArea* scroll_ = nullptr;
    QWidget* rows_ = nullptr;
    QVBoxLayout* rowsLayout_ = nullptr;
    QLabel* note_ = nullptr;
    QLabel* noteIcon_ = nullptr;
};
