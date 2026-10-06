/**
 * @file ThreadListPopup.h
 * @brief A channel's threads, in a popup under the controls: the most recently active first.
 * @author SashexSRB
 *
 * Each with its name, how much has been said in it and when last, and a mark
 * on those the account follows. A click opens it; the button at the top
 * starts a new one. The rest comes a page at a time as the list is scrolled.
 */

#pragma once

#include <QDateTime>
#include <QFrame>
#include <QString>
#include <QVector>

class QLabel;
class QListWidget;
class QPushButton;

/**
 * @class ThreadListPopup
 * @brief A list of threads that closes when anything else is clicked.
 */
class ThreadListPopup : public QFrame {
    Q_OBJECT
public:
    /** @brief One thread, as the list shows it. */
    struct Entry {
        QString   threadId;
        QString   name;
        int       messages = 0;
        QDateTime lastActivity;
        bool      following = false;
    };

    /** @param parent The window it opens over. */
    explicit ThreadListPopup(QWidget* parent);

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

    /** @return How many are shown: where the next page starts. */
    int shownCount() const { return int(threads_.size()); }

    /**
     * @brief Opens under the controls, its right edge to theirs.
     * @param anchor Their rectangle, in global coordinates.
     */
    void popUp(const QRect& anchor);

signals:
    /** @brief A thread was clicked. */
    void openRequested(const QString& threadId);

    /** @brief The button starting one was clicked. */
    void startRequested();

    /** @brief The list was scrolled to its end, and there is more. */
    void moreWanted();

protected:
    /** @brief Paints the rounded card. */
    void paintEvent(QPaintEvent* event) override;

private:
    /** @brief Fits the list to its rows, up to eight of them, and says what is empty. */
    void refresh();

    QLabel*      title_ = nullptr;
    QPushButton* start_ = nullptr;
    QWidget*     empty_ = nullptr;
    QLabel*      emptyTitle_ = nullptr;
    QLabel*      emptyHint_ = nullptr;
    QListWidget* list_ = nullptr;
    QVector<Entry> threads_;
    bool more_ = false;
    bool loadingMore_ = false;

    friend class ThreadRowDelegate;
};
