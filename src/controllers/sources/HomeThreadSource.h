#pragma once

#include "src/controllers/channels/ControllerContext.h"
#include "src/controllers/sources/ThreadSource.h"

namespace synapsys::controller {

    class ChannelSource;

    /** MAGIC_THREAD_LIST pages for one channel of this server. */
    class HomeThreadSource : public ThreadSource {
        Q_OBJECT
    public:
        /** @param owner The channel's source, whose can() says who may start one. */
        HomeThreadSource(const ControllerContext& wiring, const ChannelSource* owner, quint64 channelId, QObject* parent = nullptr);

        const char* emptyHint() const override { return QT_TRANSLATE_NOOP("ThreadListPanel", "label.noThreadsHint"); }
        void open() override;
        void close() override { open_ = false; }
        void loadMore(int shown) override;

    private:
        void ask(int offset);

        ControllerContext w_;
        const ChannelSource* owner_;
        quint64 channelId_;
        bool open_ = false;
        bool pageAsked_ = false;   ///< A next page is asked for and has not come.
        int offset_ = 0;           ///< Where the page asked last starts.
    };

}
