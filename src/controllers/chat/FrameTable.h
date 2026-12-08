/** @file FrameTable.h @brief The frames MessageController reads: one row per magic, with what each may carry. */
#pragma once

#include <QByteArray>
#include <QFlags>
#include <QHash>
#include <QJsonObject>

#include <initializer_list>
#include <type_traits>

namespace synapsys::controller {

    class MessageController;

    /** @brief One received frame as a row reads it. */
    struct Frame {
        quint32 magic;
        const QJsonObject& obj;
        const QByteArray& raw;
    };

    /** @brief A reader for every magic, registered once, and the checks its frames go through first. */
    struct FrameTable {
        enum class Flag : quint8 {
            Remote = 1,   ///< May be about a linked server's people: takes the Plexus form first.
            Proofs = 2,   ///< Its keys or lists are proven under a linked server's head.
            KeyHead = 4,  ///< Carries this server's key-log head, which counts whatever the answer is for.
        };
        Q_DECLARE_FLAGS(Flags, Flag)

        using Run = void (*)(MessageController&, const Frame&);

        struct Row { Run run = nullptr; Flags flags; };   ///< A magic's reader and flags; no reader when it is not routed.

        QHash<quint32, Row> rows;

        /** @brief Routes each of @p magics to @p run. */
        void on(std::initializer_list<quint32> magics, Run run, Flags flags = {}) {
            for (const quint32 magic : magics) {
                Q_ASSERT(!rows.contains(magic));
                rows.insert(magic, {run, flags});
            }
        }

        /** @brief Routes each of @p magics to the handler or signal @p Method, which takes (obj), (obj, magic), (magic, obj) or the raw bytes. */
        template <auto Method>
        void on(std::initializer_list<quint32> magics, Flags flags = {}) {
            using M = decltype(Method);
            on(magics, [](MessageController& c, const Frame& f) {
                if constexpr (std::is_invocable_v<M, MessageController&, quint32, const QJsonObject&>) (c.*Method)(f.magic, f.obj);
                else if constexpr (std::is_invocable_v<M, MessageController&, const QJsonObject&, quint32>) (c.*Method)(f.obj, f.magic);
                else if constexpr (std::is_invocable_v<M, MessageController&, const QByteArray&>) (c.*Method)(f.raw);
                else (c.*Method)(f.obj);
            }, flags);
        }
    };

}

Q_DECLARE_OPERATORS_FOR_FLAGS(synapsys::controller::FrameTable::Flags)
