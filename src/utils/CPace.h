/**
 * @file CPace.h
 * @brief Password-authenticated key exchange over ristretto255, for linking a device (17d).
 * @author SashexSRB
 *
 * The new device shows six words; the user types them on a device already
 * linked. Both run this exchange over the server's relay: each sends one
 * 32-byte share, and both end with the same 32-byte key (ISK) only if they
 * used the same words. The relay sees two shares that say nothing about the
 * words, and one guess per run: a wrong guess ends the run (the key
 * confirmation fails), and the words are good for one try.
 *
 *   g   = ristretto255_from_hash(BLAKE2b-512("SynapSYS/link/cpace/v1" || framed(words, sid)))
 *   Y   = y * g                    (y a random scalar, per run)
 *   K   = y * Y_peer               (identity refused)
 *   ISK = BLAKE2b-256("SynapSYS/link/isk/v1" || framed(sid, K, Ya, Yb)), Ya the new device's share
 *
 * Key confirmation: each side sends confirmTag(isk, its role) and checks the
 * other's with checkTag(); the ISK already binds sid and both shares, so the
 * tags confirm the whole transcript.
 */

#pragma once

#include <QByteArray>

namespace synapsys::crypto {

    /**
     * @class CPace
     * @brief One run of the exchange, for one side. Not reusable: start() once, finish() once.
     */
    class CPace {
    public:
        /** @brief Which side of the link this is; the shares are ordered by it. */
        enum class Role {
            NewDevice,  ///< The device being linked (shows the words; its share is Ya).
            OldDevice   ///< The device already linked (types the words).
        };

        /** @brief Size of a share, of the ISK and of a confirmation tag, in bytes. */
        static constexpr int kBytes = 32;

        CPace() = default;
        ~CPace();

        CPace(const CPace&) = delete;
        CPace& operator=(const CPace&) = delete;

        /**
         * @brief Picks this run's secret and returns the share to send.
         * @param password The words, as LinkWords::secret() makes them (non-empty).
         * @param sid The link's session id, as both sides know it (non-empty).
         * @param role This side's role.
         * @return The 32-byte share, or empty on bad input or a second call.
         */
        QByteArray start(const QByteArray& password, const QByteArray& sid, Role role);

        /**
         * @brief Completes the run with the peer's share.
         *
         * Refuses a share that is not a canonical ristretto255 point, is the
         * identity, equals this side's own share, or leads to the identity.
         * Wipes this run's secret either way.
         *
         * @param peerShare The 32 bytes the other side sent.
         * @return The 32-byte ISK, or empty on refusal (or when start() was not called).
         */
        QByteArray finish(const QByteArray& peerShare);

        /**
         * @brief The key confirmation tag a side sends.
         * @param isk The key finish() returned.
         * @param role The sending side's role.
         * @return 32 bytes; empty when @p isk has the wrong size.
         */
        static QByteArray confirmTag(const QByteArray& isk, Role role);

        /**
         * @brief Whether a received tag is the one the peer must have sent, in constant time.
         * @param isk This side's ISK.
         * @param peerRole The peer's role.
         * @param tag What the peer sent.
         */
        static bool checkTag(const QByteArray& isk, Role peerRole, const QByteArray& tag);

    private:
        void wipe();

        QByteArray scalar_;    ///< y, wiped by finish().
        QByteArray ownShare_;  ///< Y.
        QByteArray sid_;
        Role role_ = Role::NewDevice;
        bool started_ = false;
        bool finished_ = false;
    };

}
