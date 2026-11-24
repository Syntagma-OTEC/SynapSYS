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

#include "src/ui/base/panels/PagedListPanel.h"
#include "src/ui/base/panels/RowsModel.h"

#include <QDateTime>
#include <QString>
#include <QVector>

#include <algorithm>

class QPushButton;

/** @brief A list of threads, a page of the right-hand column like the search and the inbox. */
class ThreadListPanel : public synapsys::ui::PagedListPanel {
    Q_OBJECT
public:
    /** @brief One thread, as the panel shows it; an empty id is the archived ones' heading. */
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

    /** @brief Builds the panel, a page of @p parent. */
    explicit ThreadListPanel(QWidget* parent);

    /** @brief Shows that the list is on its way. */
    void setLoading();

    /** @brief The first page of @p threads; @p mayStart shows New thread. */
    void setThreads(const QVector<Entry>& threads, bool more, bool mayStart);

    /** @brief The next page of @p threads; one already shown is not listed twice. */
    void appendThreads(const QVector<Entry>& threads, bool more);

    /** @brief The hint under "No threads yet", by its translation key. */
    void setEmptyHint(const char* key) { emptyHintKey_ = key; }

    /** @return The rows shown, the archived heading included. */
    const QVector<Entry>& threads() const { return model_->rows(); }

    /** @return How many threads are listed, the heading not counted. */
    int shownCount() const {
        return int(std::count_if(threads().cbegin(), threads().cend(), [](const Entry& e) { return !e.threadId.isEmpty(); }));
    }

signals:
    /** @brief A thread was clicked. */
    void openRequested(const QString& threadId);

    /** @brief New thread was clicked. */
    void startRequested();

private:
    /** @brief The rows, or what is empty. */
    void refresh();

    QPushButton* start_ = nullptr;
    synapsys::ui::RowsModel<Entry>* model_ = nullptr;
    const char* emptyHintKey_ = "label.noThreadsHint";
};
