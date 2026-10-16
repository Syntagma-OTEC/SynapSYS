/**
 * @file InboxPanel.h
 * @brief The inbox in the right column: recent messages that ping the account, newest first, each a card to jump to;
 *        and, on its second page, the messages the account saved.
 * @author SashexSRB
 */

#pragma once

#include <QDateTime>
#include <QVector>
#include <QWidget>

class BusyOverlay;
class QButtonGroup;
class QLabel;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QToolButton;
class InboxCardDelegate;
class SavedPanel;

/**
 * @class InboxPanel
 * @brief Shows the inbox's cards; the controller asks for them and says where a card leads.
 */
class InboxPanel : public QWidget {
    Q_OBJECT

public:
    /** @brief How a card's message pinged the account. */
    enum class Kind { You, Reply, Role, Everyone };

    /** @brief Which pings are listed; the protocol's model::search::Pings bits, and whether muted places count. */
    enum class Filter { All, You, Roles, Everyone };

    /** @brief One card. Every text is anyone's: drawn as it is, never as markup. */
    struct Item {
        QString   messageId; ///< The message.
        QString   channelId; ///< Where it is: a channel or a thread.
        QString   where;     ///< "#channel", or "#channel › thread".
        QString   author;    ///< Who wrote it.
        QDateTime sent;      ///< When.
        QString   text;      ///< What it says, plain and on one line.
        Kind      kind = Kind::You;
        bool      fresh = false; ///< Arrived since the inbox was last looked at.
    };

    /** @brief Its two pages. */
    enum class Tab { Mentions, Saved };

    explicit InboxPanel(QWidget* parent);

    Tab tab() const;
    void setTab(Tab tab);

    /** @brief The Saved page, which SavedController fills. */
    SavedPanel* saved() const { return saved_; }

    /** @brief How many are saved, on the Saved tab: "Saved · 4". */
    void setSavedCount(int count);

    Filter filter() const;
    void setFilter(Filter filter);

    /** @brief How many are new, in the heading: "Mentions · 3 new". */
    void setNewCount(int count);

    /** @brief Asked for, nothing to show yet. */
    void setLoading();

    /**
     * @brief Shows cards.
     * @param append Whether they go after those shown (the next page) or replace them.
     */
    void setItems(const QVector<Item>& items, bool more, bool append);

    /** @brief A word in place of the cards: nothing found, too fast, offline. */
    void setMessage(const QString& text);

    /** @brief Takes the fresh mark off every card. */
    void clearFresh();

    const QVector<Item>& items() const { return items_; }

signals:
    void tabChanged();
    void filterChanged();
    void itemActivated(int index);
    void moreWanted();
    void markAllReadRequested();
    void closeRequested();

protected:
    void changeEvent(QEvent* event) override;

private:
    friend class InboxCardDelegate;
    void retranslate();

    QLabel*         title_ = nullptr;
    QPushButton*    markRead_ = nullptr;
    QToolButton*    close_ = nullptr;
    QButtonGroup*   tabs_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    SavedPanel*     saved_ = nullptr;
    QButtonGroup*   chips_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QListWidget*    list_ = nullptr;
    QLabel*         message_ = nullptr;
    QLabel*         footnote_ = nullptr;
    BusyOverlay*    spinner_ = nullptr;

    QVector<Item> items_;
    int  newCount_ = 0;
    int  savedCount_ = 0;
    bool more_ = false;
    bool loadingMore_ = false;
};
