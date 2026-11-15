/**
 * @file HubSidePanel.h
 * @brief The right column beside an open hub channel (17g-5): its members grouped by server (board HubChannel), or,
 *        while the host is offline, what still works (board HubOffline).
 * @author SashexSRB
 */

#pragma once

#include <QByteArray>
#include <QFrame>
#include <QString>
#include <QVector>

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
        QString sub;           ///< "you", "name@alias", "name@alias · hub admin".
        QString letter;        ///< Whose initial while no picture is held.
        QString pictureHash;   ///< Empty for the initial.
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

    explicit HubSidePanel(QWidget* parent = nullptr);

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

signals:
    /** @brief Leave hub was pressed. */
    void leaveClicked();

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
