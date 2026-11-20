#pragma once

#include "src/controllers/sources/ThreadSource.h"

namespace synapsys::controller {

    class HubController;

    /** A hub channel's threads: the posts with replies, as the host lists them. */
    class HubThreadSource : public ThreadSource {
        Q_OBJECT
    public:
        HubThreadSource(HubController* hubs, const QString& hubKey, const QString& channelId, QObject* parent = nullptr);
        ~HubThreadSource() override { close(); }

        const char* emptyHint() const override { return QT_TRANSLATE_NOOP("ThreadListPanel", "label.hubNoThreadsHint"); }
        void open() override;
        void close() override;
        void loadMore(int) override;
        bool openThread(const QString& rootPostId) override;

        /** @return "1 reply" or "n replies". */
        static QString repliesText(int replies);

    private:
        /** @brief The list as the host gave it, or that it is on its way; nothing for another channel. */
        void give();

        HubController* hubs_;
        QString hubKey_;
        QString channelId_;
        bool open_ = false;
    };

}
