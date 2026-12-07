/**
 * @file DmRemoteLookup.h
 * @brief Asking a linked server for a person: typed as "name@alias", from a contact link, or for a friend request.
 * @author SashexSRB
 */
#pragma once

#include <QObject>

#include "src/network/wire/DmWire.h"

namespace synapsys::controller {

class DmSessionController;

/** The lookups on linked servers and their answers; one part of DmSessionController, reached by its lookup(). */
class DmRemoteLookup : public QObject {
    Q_OBJECT
public:
    explicit DmRemoteLookup(DmSessionController& owner) : owner_(owner) {}

    /** @brief friendDone()'s status when the keys found are not the contact link's (nothing pinned, nothing set up). */
    static constexpr int kFriendKeyMismatch = -1;

    /** @brief Looks up "name@alias" as typed: found or not, a pending conversation opens; anything else goes to done(). */
    void find(const QString& name, const QString& alias) { ask(name, alias, QByteArray(), QByteArray()); }

    /** @brief Looks up a contact link's person (16-byte fingerprints); said with linkChecked(), a Match kept for openFromLink(). */
    void findForLink(const QString& name, const QString& alias, const QByteArray& identityFp, const QByteArray& serverFp);

    /** @brief Looks up a friend request's person quietly; keys that are not @p linkFp's end it with kFriendKeyMismatch. */
    void findForFriend(const QString& name, const QString& alias, const QByteArray& linkFp = QByteArray());

    /** @brief Opens the conversation a contact link's Match was for (pinned already). @return false when nothing was kept for @p peer. */
    bool openFromLink(const QString& peer);

    /** @brief MAGIC_PLEXUS_DM_LOOKUP answered. */
    void onAnswered(const QJsonObject& obj);

signals:
    /** @brief A typed lookup is answered, or could not be asked; Found opens the conversation besides. */
    void done(const QString& address, synapsys::controller::dmwire::Lookup::Status status);

    /** @brief A contact link's lookup came back: @p outcome a network::contact::RemoteLinkOutcome; @p peer and the keys set on a Match. */
    void linkChecked(const QString& name, const QString& alias, int outcome, const QString& peer,
                     const QByteArray& dhPublicKey, const QByteArray& signPublicKey);

    /** @brief A findForFriend() ended: @p peer their store key when found, @p status a dmwire::Lookup::Status or kFriendKeyMismatch. */
    void friendDone(const QString& name, const QString& alias, const QString& peer, int status);

private:
    friend class DmSessionController;

    /** @brief A lookup asked, by keyOf(). */
    struct Asked {
        QString name;
        QString alias;
        QByteArray linkIdentityFp;   ///< A contact link's lookup: what it pins; empty for a typed name.
        QByteArray linkServerFp;     ///< A contact link's lookup: its server part (16 bytes).
        QString tag;                 ///< The server asked (its tag).
        quint64 seq = 0;             ///< When it was asked: the server answers in order, the oldest of a name first.
    };

    /** @return "<tag>/<name in lower case>", how lookups are kept. */
    static QString keyOf(const QString& tag, const QString& name) { return tag + QLatin1Char('/') + name.toLower(); }

    /** @brief Asks a linked server for a person; @p linkIdentityFp non-empty for a contact link's lookup. */
    void ask(const QString& name, const QString& alias, const QByteArray& linkIdentityFp, const QByteArray& linkServerFp);

    /** @brief Runs the waiting lookups again; @p timedOut: still nothing known, so said not linked. */
    void flushWaiting(bool timedOut);

    /** @brief A contact link's lookup answered: checked, kept on a Match, said with linkChecked(). */
    void answerLink(const Asked& asked, const dmwire::Lookup& answer);

    DmSessionController& owner_;
    QHash<QString, Asked> typed_;                  ///< Typed and friend requests' lookups, by keyOf().
    QHash<QString, Asked> links_;                  ///< Contact links' lookups apart: the same name never mixes them.
    QHash<QString, dmwire::Bundle> linkBundles_;   ///< Keys a link's lookup matched, by store key, until openFromLink().
    QSet<QString> friends_;                        ///< Lookups asked for a friend request: never a row.
    QList<Asked> waiting_;                         ///< Typed before the linked servers were fetched (10 s at most).
    quint64 waitRound_ = 0;
    quint64 seq_ = 0;
};

}
