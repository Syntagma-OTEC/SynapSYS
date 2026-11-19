/**
 * @file SendWaitGate.h
 * @brief When a send that has not gone through yet shows as waiting.
 * @author SashexSRB
 *
 * A send to a hub or to a person on a linked server shows "Waiting for …" only
 * once it is kShownAfterMs old: one confirmed sooner never shows as waiting at
 * all. The gate says whether a send shows yet, and wakes its owner once the
 * youngest one turns old enough.
 */
#pragma once

#include <QObject>

class QTimer;

namespace synapsys::controller {

    /**
     * @class SendWaitGate
     * @brief Holds back "waiting" for young sends, and says when to look again.
     */
    class SendWaitGate : public QObject {
        Q_OBJECT
    public:
        /** @brief How old a send is before it shows as waiting (17h-fix). */
        static constexpr qint64 kShownAfterMs = 5000;

        explicit SendWaitGate(QObject* parent = nullptr);

        /** @return Whether a send that went at @p sentMs shows as waiting at @p nowMs; an unknown time counts as old. */
        static bool shown(qint64 sentMs, qint64 nowMs) { return sentMs <= 0 || nowMs - sentMs >= kShownAfterMs; }

        /** @brief Asks for due() once a send that went at @p sentMs is old enough; nothing for one that already is. */
        void wakeFor(qint64 sentMs, qint64 nowMs);

    signals:
        /** @brief A send held back turned old enough: what shows it should be drawn again. */
        void due();

    private:
        QTimer* timer_;
    };

}
