/**
 * @file ThreadListPanel.h
 * @brief A channel's threads, in the right-hand column: the most recently active first.
 * @author SashexSRB
 *
 * Each with its name, how much has been said in it and when last, and a mark
 * on those the account follows. A click opens it; the button at the top
 * starts a new one. The rest comes a page at a time as the list is scrolled.
 */

#pragma once

#include <QDateTime>
#include <QString>
#include <QVector>
#include <QWidget>

#include <algorithm>

class QLabel;
class QListWidget;
class QPushButton;
class QToolButton;

/**
 * @class ThreadListPanel
 * @brief A list of threads, a page of the right-hand column like the search and the inbox.
 */
class ThreadListPanel : public QWidget {
    Q_OBJECT
public:
    /** @brief One thread, as the list shows it. */
    struct Entry {
        QString   threadId;
        QString   name;
        int       messages = 0;
        QDateTime lastActivity;
        bool      following = false;
        bool      locked = false;
        bool      archived = false;    ///< Listed after the others, under their own heading.
        bool      isPrivate = false;
        QString   summary{};           ///< The line under the name instead of how many messages and when (a hub's); empty for that.
    };

    /** @param parent The column it is a page of. */
    explicit ThreadListPanel(QWidget* parent);

    /** @brief Shows that the list is on its way. */
    void setLoading();

    /**
     * @brief Shows the first page.
     * @param threads The most recently active first.
     * @param more Whether another page follows.
     * @param mayStart Whether the button starting one is offered.
     */
    void setThreads(const QVector<Entry>& threads, bool more, bool mayStart);

    /** @brief Adds the next page under the ones shown; one already shown is left out. */
    void appendThreads(const QVector<Entry>& threads, bool more);

    /**
     * @brief A Plexus Hub channel's threads (17g-6a): no button starting one (a post's Reply in thread does), the
     *        rows' own summaries, and the hub's words when there are none.
     */
    void setHubMode(bool hub);

    /** @return How many are shown: where the next page starts. */
    int shownCount() const {
        return int(std::count_if(threads_.cbegin(), threads_.cend(), [](const Entry& e) { return !e.threadId.isEmpty(); }));
    }

signals:
    /** @brief A thread was clicked. */
    void openRequested(const QString& threadId);

    /** @brief The button starting one was clicked. */
    void startRequested();

    /** @brief The list was scrolled to its end, and there is more. */
    void moreWanted();

    /** @brief The cross at the top was clicked. */
    void closeRequested();

private:
    /** @brief Shows the rows, or says what is empty. */
    void refresh();

    QLabel*      title_ = nullptr;
    QPushButton* start_ = nullptr;
    QToolButton* close_ = nullptr;
    QWidget*     empty_ = nullptr;
    QLabel*      emptyTitle_ = nullptr;
    QLabel*      emptyHint_ = nullptr;
    QListWidget* list_ = nullptr;
    QVector<Entry> threads_;
    bool more_ = false;
    bool loadingMore_ = false;
    bool hubMode_ = false;

    friend class ThreadRowDelegate;
};
