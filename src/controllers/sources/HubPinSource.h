#pragma once

#include "src/controllers/sources/PinSource.h"

namespace synapsys::controller {

    class HubController;

    /** An open hub channel's pins: asked from the host while the list is open, those of blocked people left out; no search. */
    class HubPinSource : public PinSource {
        Q_OBJECT
    public:
        explicit HubPinSource(HubController* hubs, QObject* parent = nullptr);

        void open(const QString&) override;
        void close() override;
        void loadMore() override;
        MessageSource::Outcome setPinned(const QString& messageId, bool pin) override;
        void jump(const QString& messageId) override { emit jumpWanted(messageId); }

    signals:
        void jumpWanted(const QString& postId);

    private:
        /** @brief The list as the host gave it, or that it is on its way. */
        void give();

        HubController* hubs_;
        bool open_ = false;
    };

}
