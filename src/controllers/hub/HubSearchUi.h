/**
 * @file HubSearchUi.h
 * @brief The Search page of an open Plexus Hub (17g-6b, F7): the local search panel's look in the hub's side column, its
 *        query read with the local filters (from:, in:, has:, before:, after:) and sent to the hub's host, what came
 *        back listed with author, channel, time and a thread marker.
 *
 * The host runs the search over the hub's posts and replies (F6); every result is checked here as a post is, in the
 * channel it is in, and results by people this account blocked are left out (E5).
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/hub/HubWire.h"
#include "src/ui/components/elements/Search/SearchPanel.h"
#include "src/utils/SearchQuery.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVector>

#include <functional>

class QTimer;

namespace synapsys::controller {

    class HubController;

    /**
     * @class HubSearchUi
     * @brief Reads the hub search panel, asks HubController, shows what it holds.
     */
    class HubSearchUi : public QObject {
        Q_OBJECT
    public:
        HubSearchUi(HubController* hubs, SearchPanel* panel, QObject* parent = nullptr);

        /** @brief Connects the panel and HubController; call once. */
        void connectSignals();

        /** @brief "name@alias" of a member, or the name alone for this server's people. */
        void setAddress(std::function<QString(const QString& fp, const QString& userId)> address) { address_ = std::move(address); }

        /** @brief Whether this account blocked a member (E5): their results are left out. */
        void setBlockedTest(std::function<bool(const QString& fp, const QString& userId)> blocked) { blocked_ = std::move(blocked); }

        /** @brief The page shows (the field ready, the last search again or the filters) or not. */
        void setShown(bool shown);

        /** @return The panel, for the UI harness. */
        SearchPanel* panel() const { return panel_; }

        /** @brief Runs what is in the field now, for the UI harness and Return. */
        void runNow();

    signals:
        /** @brief A result was chosen: its channel, the post, and for a reply its thread's root (empty for a post). */
        void openRequested(const QString& channelId, const QString& postId, const QString& threadRoot);

        /** @brief The panel's cross or Escape. */
        void closeRequested();

    private:
        void edited();
        void run(bool force);
        void chooseHint(int index);
        void activate(int index);
        void refresh();
        void updatePlaceholder();

        /** @return What can be typed next at @p typed. */
        QVector<SearchPanel::Hint> hintsFor(const utils::TypedFilter& typed) const;

        /** @return The members and channels a filter may name in the open hub, with numbers for the members. */
        utils::SearchNames names() const;

        /** @return @p words of hub @p key with its mention tokens as names ("@name", "#channel"; 17h-fix). */
        QString plainMentions(const QString& key, const QString& words) const;

        HubController* hubs_;
        QPointer<SearchPanel> panel_;   ///< A widget of the page: it may go before this does.
        QTimer* debounce_ = nullptr;
        std::function<QString(const QString&, const QString&)> address_;
        std::function<bool(const QString&, const QString&)> blocked_;
        mutable QHash<quint64, QPair<QString, QString>> memberByNumber_;   ///< names()' numbers -> (fp, userId).
        QString shownKey_;            ///< The query shown (hub and words), so the same one is not run twice.
        QString words_;               ///< The words of the search shown, for marking them.
        QVector<hubwire::Found> listed_;   ///< The results as listed, in order.
        int consumed_ = 0;            ///< Results of HubController's list taken in (listed or left out).
        int leftOut_ = 0;             ///< Of those, left out (blocked authors).
        QString firstId_;             ///< The first result's postId, to tell a further page from a new list.
        bool shown_ = false;
        bool waitingForHost_ = false; ///< The search shown waits for the hub's host: run again when it is back.
    };
}
