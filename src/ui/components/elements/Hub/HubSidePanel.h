/**
 * @file HubSidePanel.h
 * @brief The right column beside an open hub channel (17g-5): its members grouped by server (board HubChannel), or,
 *        while the host is offline, what still works (board HubOffline).
 * @author SashexSRB
 */

#pragma once

#include <QByteArray>
#include <QColor>
#include <QFrame>
#include <QRect>
#include <QString>
#include <QVector>

#include <functional>
#include <optional>

class QLabel;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QVBoxLayout;
class HubPeopleView;

/**
 * @class HubSidePanel
 * @brief Members or facts, in the members list's place.
 */
class HubSidePanel : public QFrame {
    Q_OBJECT
public:
    /** @brief One member row: 34 px, the picture 24 px, the name over a line. */
    struct Person {
        QString name;          ///< Shown name.
        QString sub;           ///< "you", "name@alias", "name@alias · hub admin", "name@alias · hub moderator".
        QString letter;        ///< Whose initial while no picture is held.
        QString pictureHash;   ///< Empty for the initial.
        QString fp;            ///< Their server (empty for this one) and account: who a menu acts on (17g-6a).
        QString userId;
        bool menu = false;     ///< The viewer may act on them: a right click opens their menu.
    };

    /** @brief One server's group. */
    struct Group {
        QString head;          ///< "SYNTAGMA · YOUR SERVER · 62".
        QString server;        ///< Its shown name, on its badge.
        QByteArray serverKey;
        QString serverIcon;
        QVector<Person> people;
    };

    /** @brief One fact while the host is offline. */
    struct Fact {
        bool works = true;     ///< Green dot when it works, amber when it waits.
        QString text;
    };

    /** @brief How this server's roster shows one of its members (17h-fix): their presence, own status line, name color. */
    struct LocalLook {
        int status = -1;       ///< UsersTreeModel::UserStatus; -1 when not known (no mark, no fade).
        QString customStatus;  ///< The line they chose; shown in the hub detail's place, the detail then on hover.
        QColor nameColor;      ///< Their highest colored role's color; invalid for the default.
    };

    explicit HubSidePanel(QWidget* parent = nullptr);

    /** @brief Where this server's members' looks come from (the roster), by user id; set once at start-up. */
    static void setLocalLooks(std::function<std::optional<LocalLook>(const QString& userId)> source);

    /** @brief This server's roster changed (presence, status lines, roles): every members panel draws again. */
    static void localLooksChanged();

    /**
     * @brief The members, by server (board HubChannel).
     * @param count "214 · 3 servers".
     * @param groups In order: this server, the host, the rest.
     * @param note The foot's note on who stores the hub.
     */
    void setMembers(const QString& count, const QVector<Group>& groups, const QString& note);

    /** @brief What still works while the host is offline (board HubOffline). */
    void setOffline(const QString& title, const QVector<Fact>& facts);

    /** @return Whether it shows the facts. */
    bool showsOffline() const;

    /** @return Leave hub under the members (finding 11). */
    QPushButton* leaveButton() const { return leave_; }

    /** @return The words shown, for the UI harness. */
    QStringList texts() const;

    /** @brief Opens the menu of the member shown at @p pos (the people's own coordinates), as a right click does; for the harness. */
    void requestMenuAt(const QPoint& pos);

    /** @brief Clicks the member shown at @p pos (the people's own coordinates), as a left click does; for the harness. */
    void requestClickAt(const QPoint& pos);

    /** @return Where a member's row is, in the people view's coordinates; an empty rect when they are not listed. */
    QRect personRect(const QString& fp, const QString& userId) const;

signals:
    /** @brief Leave hub was pressed. */
    void leaveClicked();

    /** @brief A member the viewer may act on was right-clicked: their menu at @p globalPos (17g-6a). */
    void personMenuRequested(const QString& fp, const QString& userId, const QPoint& globalPos);

    /** @brief A member's row was clicked: their card beside @p globalRowRect, their row on the screen (17h-fix). */
    void personClicked(const QString& fp, const QString& userId, const QRect& globalRowRect);

protected:
    void changeEvent(QEvent* event) override;

private:
    QLabel* title_ = nullptr;
    QLabel* count_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QWidget* membersPage_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    HubPeopleView* people_ = nullptr;
    QLabel* noteIcon_ = nullptr;
    QLabel* note_ = nullptr;
    QPushButton* leave_ = nullptr;
    QScrollArea* factsScroll_ = nullptr;
    QWidget* factsPage_ = nullptr;
    QVBoxLayout* factsLayout_ = nullptr;
    QVector<Fact> facts_;
};
