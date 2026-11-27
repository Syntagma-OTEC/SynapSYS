/**
 * @file ThreadFromServer.h
 * @brief A thread as the client reads it from the server.
 * @author SashexSRB
 */

#pragma once

#include "src/model/Thread.h"
#include "src/content/TextSanitize.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSet>

namespace synapsys::model {

    /** @brief Most followers of one thread read from the server; far past any real thread. */
    inline constexpr int kMaxReadFollowers = 100000;

    /** @brief Thread::fromJson(), for what a server sent. @return The thread. */
    inline Thread threadFromServer(const QJsonObject& o) {
        QJsonObject withoutFollowers = o;
        withoutFollowers.remove(QStringLiteral("followers"));
        Thread t = Thread::fromJson(withoutFollowers);
        t.name = text::displayName(t.name, kThreadNameMax);

        const QJsonArray followers = o.value(QStringLiteral("followers")).toArray();
        QSet<quint64> seen;
        for (const QJsonValue& v : followers) {
            if (t.followers.size() >= kMaxReadFollowers) break;
            const quint64 f = v.toString().toULongLong();
            if (f == 0 || seen.contains(f)) continue;
            seen.insert(f);
            t.followers.append(f);
        }
        return t;
    }
}
