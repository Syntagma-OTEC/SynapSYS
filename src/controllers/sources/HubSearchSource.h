#pragma once

#include "src/controllers/hub/HubWire.h"
#include "src/controllers/sources/SearchSource.h"

#include <QHash>

namespace synapsys::controller {

    class HubController;

    /** The open hub's search: the host runs it; every result is checked here as a post is, and blocked people's left out. */
    class HubSearchSource : public SearchSource {
        Q_OBJECT
    public:
        explicit HubSearchSource(HubController* hubs, QObject* parent = nullptr);

        QString placeholder() const override;
        QString placeKey() const override;
        utils::SearchNames names() const override;
        Offer offer() const override;
        QString refusal(const utils::SearchQuery& query) const override;
        void run(const utils::SearchQuery& query) override;
        void loadMore() override;
        void stop() override;

        void activate(const SearchPanel::Result& result) override {
            emit foundWanted(result.channelId, result.messageId, roots_.value(result.messageId));
        }

    signals:
        void foundWanted(const QString& channelId, const QString& postId, const QString& threadRoot);

    private:
        hubwire::SearchRequest requestFor(const utils::SearchQuery& query) const;
        void refresh();

        static QString searchText(const char* key);

        /** @brief A result's words, at most. */
        static constexpr int kSearchExcerpt = 400;

        HubController* hubs_;
        mutable QHash<quint64, QPair<QString, QString>> memberByNumber_;   ///< names()' numbers -> (fp, userId).
        QStringList listed_;                 ///< The results taken in, in order.
        QHash<QString, QString> roots_;      ///< A reply's thread root, by its postId.
        int consumed_ = 0;                   ///< Results of HubController's list taken in (listed or left out).
        int leftOut_ = 0;                    ///< Of those, left out (blocked authors).
        QString firstId_;                    ///< The first result's postId, to tell a further page from a new list.
        bool active_ = false;                ///< run() until stop().
        bool waitingForHost_ = false;        ///< The search shown waits for the hub's host: run again when it is back.
    };

}
