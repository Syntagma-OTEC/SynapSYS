/**
 * @file HubMessageSource.h
 * @brief A hub channel's posts as a MessageSource: signed acts through HubController.
 * @author SashexSRB
 */
#pragma once

#include "src/controllers/hub/HubController.h"
#include "src/controllers/sources/MessageSource.h"

namespace synapsys::controller {

    /** Posts, edits and takes down posts in the open hub channel, and loads older ones. */
    class HubMessageSource : public MessageSource {
        Q_OBJECT
    public:
        explicit HubMessageSource(HubController* hubs, QObject* parent = nullptr);

        Outcome send(const QString& channelId, const QString& content, const QStringList& attachmentIds) override;
        Outcome edit(const QString& messageId, const QString& channelId, const QString& content) override;
        Outcome remove(const QString& messageId, const QString& channelId) override;
        void loadOlder() override;

        /** @return What a refused act comes to, as a warning; done for none (an empty post is nothing to warn of). */
        static Outcome outcomeOf(HubController::ActError result);

        /** @return @p body with the file tokens of @p oldText it lacks put back (F3: an edit keeps its files, never adds). */
        static QString keepTokens(const QString& oldText, const QString& body);

    private:
        HubController* hubs_;
    };

}
