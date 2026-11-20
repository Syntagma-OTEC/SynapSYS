/**
 * @file SearchSource.h
 * @brief Where the search panel's query runs: this server's channels (HomeSearchSource), the open conversation
 *        (ConversationSearchSource), or an open Plexus Hub's host (HubUiController's). SearchController reads the panel
 *        and shows what the place's source finds.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/components/elements/Search/SearchPanel.h"
#include "src/utils/SearchQuery.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

namespace synapsys::controller {

    /**
     * @class SearchSource
     * @brief One place's search: what may be typed there, what it refuses, the results a page at a time.
     */
    class SearchSource : public QObject {
        Q_OBJECT
    public:
        using QObject::QObject;

        /** @brief What the hints offer here. */
        struct Offer {
            QStringList keys;            ///< The filters, in the order offered ("from", "in", ...).
            QStringList kinds;           ///< What has: takes ("link", "image", ...).
            QString openChannel;         ///< The channel open, offered first for in:; empty for none.
            QString openChannelDetail;   ///< Its hint's detail ("this channel").
        };

        /** @return The field's placeholder. */
        virtual QString placeholder() const = 0;

        /** @return Where results belong: they stay while it does, and a search goes again when it changes. */
        virtual QString placeKey() const = 0;

        /** @return Who and what a filter may name here. */
        virtual utils::SearchNames names() const = 0;

        /** @return What the hints offer here. */
        virtual Offer offer() const = 0;

        /** @return Why @p query cannot go here, said in the panel; empty when it can. */
        virtual QString refusal(const utils::SearchQuery&) const { return {}; }

        /** @brief Runs @p query: searching(), then found() or message(). */
        virtual void run(const utils::SearchQuery& query) = 0;

        /** @brief The next page of what was found. */
        virtual void loadMore() = 0;

        /** @brief A result chosen: where it is opens at it. */
        virtual void activate(const SearchPanel::Result& result) = 0;

        /** @brief The search was put away or cleared: what is on its way is no longer wanted. */
        virtual void stop() {}

    signals:
        void searching();

        /** @brief In the results' place: an error, a refusal, the index being built. */
        void message(const QString& text);

        /** @brief Results, newest first; @p append adds them to those shown. */
        void found(const QVector<SearchPanel::Result>& results, qint64 total, bool more, bool append);

        /** @brief Beside the count: a later page that did not come. */
        void note(const QString& text);

        /** @brief What could not be answered can be now (the index done, the host back): the search goes again. */
        void runAgain();
    };
}
