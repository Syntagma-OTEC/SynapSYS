/** @file EndReasons.h @brief The server's reasons that end a session, as its error frame carries them, in one list. */
#pragma once

#include <QString>
#include <QStringList>

namespace synapsys::network {

    /** @return Whether @p reason is the server ending this session, not a refusal of one request. */
    inline bool endsSession(const QString& reason) {
        static const QStringList ending = {
            QStringLiteral("KICKED_BY_ADMIN"), QStringLiteral("BANNED_BY_ADMIN"), QStringLiteral("ACCOUNT_DELETED"),
            QStringLiteral("ACCOUNT_RESTRICTED"), QStringLiteral("PASSWORD_CHANGED"), QStringLiteral("SESSION_REVOKED"),
            QStringLiteral("DEVICE_ELSEWHERE"), QStringLiteral("DEVICE_REMOVED"),
        };
        return ending.contains(reason);
    }

    /** @return Whether @p reason ends the account's remembered sign-in too: all but another device taking the session over. */
    inline bool endsRememberedSignIn(const QString& reason) {
        return endsSession(reason) && reason != QLatin1String("DEVICE_ELSEWHERE");
    }

}
