/**
 * @file QuickSwitcher.h
 * @brief Ctrl+K: type part of a name, press Return, and you are there.
 * @author SashexSRB
 *
 * Lists the server's channels and your conversations. With nothing typed,
 * what has something new comes first, mentions before the rest; typing
 * narrows the list to names that start with, contain, or spell out what was
 * typed, in that order. Up and Down move through it without leaving the
 * search field.
 */

#pragma once

#include <QString>
#include <QVector>
#include <QWidget>

class QLineEdit;
class QListWidget;
class QLabel;

/**
 * @class QuickSwitcher
 * @brief The content of the Ctrl+K overlay: a search field over the places it finds.
 */
class QuickSwitcher : public QWidget {
    Q_OBJECT
public:
    /**
     * @struct Target
     * @brief One place to go.
     */
    struct Target {
        enum class Kind { Channel, Conversation, Server, ContactLink, RemoteAddress };
        Kind    kind = Kind::Channel;
        QString id;           ///< The channel's id, the peer's user id, the saved server's id, a contact link (17b) pasted in,
                              ///< or "name@alias" typed for someone on a linked server (17g-2).
        QString name;         ///< What it is called in the sidebar.
        QString detail;       ///< Its category, for a channel; its keys ("Ctrl+2"), for a server; empty for a conversation.
        QString iconBase64;   ///< A server's picture; empty for its initials.
        bool    unread = false; ///< Something arrived there unread.
        int     mentions = 0; ///< How many of those name you; for a conversation, how many are waiting.
        bool    current = false; ///< It is the one open now.
    };

    /**
     * @brief Builds the switcher.
     * @param targets Every place it can go, in sidebar order.
     * @param parent Parent widget.
     */
    explicit QuickSwitcher(const QVector<Target>& targets, QWidget* parent = nullptr);

    /**
     * @brief How well a name matches what was typed.
     * @param name The name.
     * @param typed What was typed, already lower-cased and stripped of a leading # or @.
     * @return 0 for no match; higher is better: a prefix, then the start of a word, then anywhere, then its letters in order.
     */
    static int score(const QString& name, const QString& typed);

signals:
    /**
     * @brief A place was picked; the switcher has closed.
     * @param target Where to go.
     */
    void chosen(const QuickSwitcher::Target& target);

protected:
    /** @brief Up, Down, Page Up and Page Down in the search field move through the list. */
    bool eventFilter(QObject* watched, QEvent* event) override;

    /** @brief Puts the cursor in the search field. */
    void showEvent(QShowEvent* event) override;

private:
    /** @brief Lists what matches the search field. */
    void refilter();

    /** @brief Goes to the row picked, closing the switcher. */
    void choose();

    QVector<Target> targets_;
    int linkIndex_ = -1;     ///< Where a contact link pasted into the search field sits in targets_ (17b); -1 for none.
    int remoteIndex_ = -1;   ///< Where "name@alias" typed into the search field sits in targets_ (17g-2); -1 for none.
    QLineEdit*   search_ = nullptr;
    QListWidget* list_   = nullptr;
    QLabel*      empty_  = nullptr;
};
