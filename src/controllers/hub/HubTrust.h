/**
 * @file HubTrust.h
 * @brief Every client-side check of what a hub shows, in one place.
 * @author SashexSRB
 *
 * Hub posts are signed by their authors and checked here, on the client: a
 * host could otherwise put words in anyone's mouth. Cards, posts, edits and
 * the signature on this account's own acts all go through this class, so no
 * part of the client keeps a check of its own. The views show the verdicts;
 * they never decide them.
 */
#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>

#include "src/controllers/hub/HubWire.h"

namespace synapsys::controller {

    class HubController;

    /** Checks cards and posts against what the hubs' controller holds, and signs this account's acts. */
    class HubTrust {
    public:
        explicit HubTrust(const HubController& hubs);

        /** @return Whether a held card verifies and, for this server's own people in a hub hosted elsewhere, matches what this client knows of them (finding 2). */
        bool cardOk(const QString& hubKey, const hubwire::Card& card) const;

        /** @return The author's server key for checks (D5). */
        hubwire::ServerKey authorKey(const QString& hubKey, const QString& fp) const;

        /** @return One post's check against what is held, in a channel of a hub. */
        hubwire::Verdict verify(const QString& hubKey, const QString& channelId, const hubwire::Post& post) const;

        /** @brief Signs @p op (again, with its time as it is now). */
        bool sign(hubwire::WaitingOp& op) const;

        /** @brief Takes off an edit that does not verify from a post that does (finding 10, review 2). */
        static void stripForgedEdit(hubwire::Post& post, const hubwire::Verdict& verdict);

        /** @brief Forgets every verdict worked out, as when cards, servers or keys may have changed. */
        void forget();

        /** @return "name@server" of a hub member, from their card when it is held. */
        QString addressOf(const QString& hubKey, const QString& fp, const QString& userId) const;

        /** @return Whether this account blocked the author. */
        bool blocked(const QString& hubKey, const QString& fp, const QString& userId) const;

        /** @return The line a post that failed its check shows in place of its words. */
        QString quietLine(const QString& hubKey, const QString& fp, const QString& userId) const;

        /** @return A post's verified words on one line, never a file token; the quiet line when it failed its check. */
        QString excerpt(const QString& hubKey, const hubwire::Post& post, hubwire::Check check) const;

    private:
        const HubController& hubs_;

        /** @brief "<hubKey>|<memberKey>|<signPub>|<issuedAt>|<host>" -> whether that card verified. */
        mutable QHash<QString, bool> cardOk_;
        mutable QHash<QByteArray, hubwire::Verdict> verdicts_;  ///< verdictKey() -> its verdict (review E-M1).

        /** @brief Verdicts kept before the cache starts again (each a 32-byte key). */
        static constexpr int kVerdictsKept = 20000;
    };

}
