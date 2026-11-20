/**
 * @file ConversationSearchSource.h
 * @brief The open conversation searched on this device: it is end-to-end encrypted and only this device can read it,
 *        so it is searched in what is loaded, which for a conversation is all of it.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/sources/SearchSource.h"

#include <QHash>
#include <QSet>

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class ChannelController;
    class UiController;

    /**
     * @class ConversationSearchSource
     * @brief Finds in the conversation's messages, each split into words once; shows a page at a time.
     */
    class ConversationSearchSource : public SearchSource {
        Q_OBJECT
    public:
        ConversationSearchSource(UiController* ui, session::ClientSession* session, ChannelController* channels, QObject* parent = nullptr);

        QString placeholder() const override;
        QString placeKey() const override;
        utils::SearchNames names() const override;
        Offer offer() const override;
        void run(const utils::SearchQuery& query) override;
        void loadMore() override;
        void activate(const SearchPanel::Result& result) override;

    private:
        /** @brief A message, split into words once. */
        struct Words {
            QString          content;
            QSet<QString>    words;
            quint8           has = 0;
            QVector<quint64> mentions;
        };

        UiController* ui_;
        session::ClientSession* session_;
        ChannelController* channels_;
        utils::SearchQuery query_;
        QHash<QString, Words> words_;           ///< The open conversation's messages, by id; kept while it stays open.
        QString wordsPeer_;
        QVector<SearchPanel::Result> found_;    ///< Everything found, newest first; shown a page at a time.
        int shown_ = 0;
    };
}
