/**
 * @file MembersPanel.h
 * @brief The members column: the users tree, and around it what a place says of its members (board HubChannel: a head
 *        with how many, a note and an action at the foot), or in its place what still works while they are out of
 *        reach (board HubOffline).
 * @author SashexSRB
 */

#pragma once

#include <QFrame>
#include <QModelIndex>
#include <QString>
#include <QStringList>
#include <QVector>

class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;
class UsersTreeView;

/**
 * @class MembersPanel
 * @brief The users tree alone, as this server's channels show it, or framed with a head and a foot.
 */
class MembersPanel : public QFrame {
    Q_OBJECT
public:
    /** @brief One thing that still works (a green dot) or waits (amber). */
    struct Fact {
        bool works = true;
        QString text;

        bool operator==(const Fact& o) const { return works == o.works && text == o.text; }
    };

    /** @brief What the column says around the rows. An empty title: the rows alone, unframed. */
    struct Frame {
        QString title;          ///< "Members", or "While <host> is offline".
        QString count;          ///< Beside the title: "214 · 3 servers".
        QString note;           ///< At the foot, beside an info glyph; empty for none.
        QString action;         ///< A danger-text button under the note ("Leave hub"); empty for none.
        QVector<Fact> facts;    ///< Shown in the rows' place when there are any.

        bool operator==(const Frame& o) const {
            return title == o.title && count == o.count && note == o.note && action == o.action && facts == o.facts;
        }
        bool operator!=(const Frame& o) const { return !(*this == o); }
    };

    /** @brief Takes @p list into the panel, between its head and its foot. */
    explicit MembersPanel(UsersTreeView* list, QWidget* parent = nullptr);

    /** @return The users tree. */
    UsersTreeView* list() const { return list_; }

    /** @brief Shows @p frame around the rows. */
    void setFrame(const Frame& frame);

    /** @return Whether the facts show in the rows' place. */
    bool showsFacts() const;

    /** @return The foot's action, for the UI harness. */
    QPushButton* actionButton() const { return action_; }

    /** @return The row whose member is @p userId of the server @p server (empty for this one); invalid when not listed. */
    QModelIndex rowOf(const QString& server, const QString& userId) const;

    /** @return The words shown, for the UI harness: the head, then each group and "name / detail", then the foot. */
    QStringList texts() const;

signals:
    /** @brief The foot's action was pressed. */
    void actionClicked();

protected:
    void changeEvent(QEvent* event) override;

private:
    void showFacts(const QVector<Fact>& facts);

    UsersTreeView* list_ = nullptr;
    Frame frame_;
    QWidget* head_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* count_ = nullptr;
    QScrollArea* factsScroll_ = nullptr;
    QWidget* factsPage_ = nullptr;
    QVBoxLayout* factsLayout_ = nullptr;
    QWidget* foot_ = nullptr;
    QWidget* noteBox_ = nullptr;
    QLabel* noteIcon_ = nullptr;
    QLabel* note_ = nullptr;
    QPushButton* action_ = nullptr;
};
