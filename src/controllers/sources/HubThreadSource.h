#pragma once

#include "src/controllers/sources/ThreadSource.h"

namespace synapsys::controller {

    class HubController;

    /** A hub channel's threads: the posts with replies, as the host lists them. */
    class HubThreadSource : public ThreadSource {
        Q_OBJECT
    public:
        /** @param replies The open thread's rows (HubMessageSource::threadRows()). */
        HubThreadSource(HubController* hubs, const QString& hubKey, const QString& channelId, UiMessageModel* replies = nullptr,
                        QObject* parent = nullptr);
        ~HubThreadSource() override { close(); }

        const char* emptyHint() const override { return QT_TRANSLATE_NOOP("ThreadListPanel", "label.hubNoThreadsHint"); }
        void open() override;
        void close() override;
        void loadMore(int) override;
        bool openThread(const QString& rootPostId) override;
        Shown shown() const override;
        void closeThread() override;
        void loadOlderReplies() override;

        /** @return "1 reply" or "n replies". */
        static QString repliesText(int replies);

    private:
        /** @brief The list as the host gave it, or that it is on its way; nothing for another channel. */
        void give();

        /** @return Whether the hub's open channel is this one. */
        bool here() const;

        HubController* hubs_;
        QString hubKey_;
        QString channelId_;
        UiMessageModel* replies_;
        bool open_ = false;
        bool threadOpen_ = false;   ///< A thread of this channel open: the members wait while it fills the column.
    };

}
