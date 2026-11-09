/**
 * @file MediaFocus.h
 * @brief One thing plays at a time: a video, or the media dock's sound.
 * @author SashexSRB
 */

#pragma once

#include <QObject>

namespace synapsys::utils {

    /**
     * @class MediaFocus
     * @brief Says who has started playing, so everything else playing pauses.
     */
    class MediaFocus : public QObject {
        Q_OBJECT
    public:
        static MediaFocus& instance() {
            static MediaFocus focus;
            return focus;
        }

        /** @brief @p who has started playing. */
        void claim(QObject* who) { emit claimed(who); }

    signals:
        /** @brief Someone started playing; whoever else is, pauses. */
        void claimed(QObject* who);

    private:
        MediaFocus() = default;
    };

}
