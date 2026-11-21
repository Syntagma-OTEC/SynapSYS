#pragma once

#include "src/ui/components/elements/Threads/ThreadListPanel.h"

#include <QObject>

class UiMessageModel;

namespace synapsys::controller {

    /** One channel's threads as the Threads list shows them, a page at a time. */
    class ThreadSource : public QObject {
        Q_OBJECT
    public:
        using QObject::QObject;

        struct Page {
            QVector<ThreadListPanel::Entry> threads;
            bool more = false;       ///< Another page follows.
            bool mayStart = false;   ///< New thread is offered.
        };

        /** @return The translation key of what the empty list says. */
        virtual const char* emptyHint() const = 0;

        virtual void open() = 0;
        virtual void close() {}
        virtual void loadMore(int shown) = 0;

        /** @return Whether it opened the thread itself; otherwise ThreadController opens it. */
        virtual bool openThread(const QString&) { return false; }

        /** A thread it opened itself, as the thread panel shows it; no replies while none is open. */
        struct Shown {
            QString title;
            QString line;
            UiMessageModel* replies = nullptr;
        };

        virtual Shown shown() const { return {}; }
        virtual void closeThread() {}
        virtual void loadOlderReplies() {}

    signals:
        /** @brief A thread it opened itself opened, closed or changed its header. */
        void threadChanged();

        void loading();
        void firstPage(const synapsys::controller::ThreadSource::Page& page);
        void nextPage(const synapsys::controller::ThreadSource::Page& page);
    };

}
