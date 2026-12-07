/**
 * @file DmPeerTrust.h
 * @brief The keys pinned for each person written to: first contact, changed keys, safety numbers, verified state.
 * @author SashexSRB
 */
#pragma once

#include <QObject>
#include <QSet>

namespace synapsys::controller {

class DmSessionController;

/** Decides which keys a conversation may agree on and what a human checked; one part of DmSessionController, reached by its trust(). */
class DmPeerTrust : public QObject {
    Q_OBJECT
public:
    explicit DmPeerTrust(DmSessionController& owner) : owner_(owner) {}

    /** @brief Shows the safety words of a conversation and records the answer: the header, the banner, the list's menu. */
    void showWords(const QString& peerKey);

    /** @return The safety number of the conversation with a pinned peer; empty when none is pinned. */
    QString safetyNumberFor(const QString& peerKey) const;

    /** @return The safety number with a peer whose keys are given, pinned or not (a held request's). */
    QString safetyNumberWith(const QString& peerKey, const QByteArray& dhPublicKey, const QByteArray& signPublicKey) const;

    /** @brief Marks a pinned identity verified, or not ("words", "call" or "link"), and says so. @return Whether it was written. */
    bool markVerified(const QString& peerKey, bool verified, const QString& by = QString());

    /** @brief Pins keys a human checked as verified; a link never replaces a pinned key. @return Whether they are pinned. */
    bool pinVerified(const QString& peerKey, const QByteArray& dhPublicKey, const QByteArray& signPublicKey, const QString& by);

    /** @brief Fetches a person's identity for a first-contact check; answered by identityFetched() or identityFetchFailed(). */
    void fetchIdentity(const QString& peerKey);

    /** @brief Pushes the stored verified state onto the conversation row. */
    void refreshBadge(const QString& peerKey);

    /** @brief Tells the user, once and from the event loop, that the pinned contacts' file was damaged and set aside. */
    void reportDamaged();

    /** @brief Pins a peer's identity on first contact or asks the user about a changed one. @return Whether the handshake may go on. */
    bool trustIdentity(const QString& peerKey, const QByteArray& dhPublicKey, const QByteArray& signPublicKey);

signals:
    /** @brief A conversation's verified state changed (its safety number confirmed, or not). */
    void verifiedChanged(const QString& peerUserId, bool verified);

    /** @brief The identity asked for by fetchIdentity() came, signed by the server. */
    void identityFetched(const QString& peerKey, const QByteArray& dhPublicKey, const QByteArray& signPublicKey);

    /** @brief The identity asked for by fetchIdentity() did not come, or was not signed by the server. */
    void identityFetchFailed(const QString& peerKey);

private:
    friend class DmSessionController;

    /** @return The username @p peerKey is known under from the roster; empty when it has none. */
    QString knownName(const QString& peerKey) const;

    DmSessionController& owner_;
    QSet<QString> wanted_;   ///< Identities asked for by fetchIdentity(), not answered yet.
};

}
