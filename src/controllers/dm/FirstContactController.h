/**
 * @file FirstContactController.h
 * @brief First contact (Phase 17b-1): contact links, safety words, the unverified banner, held requests.
 * @author SashexSRB
 *
 * - "Share my contact": this account's link (ContactLink.h) as text and QR code.
 * - Opening a link: pasted into the switcher or New message, or handed to the
 *   app by the system. The server must be the one the link names, with the key
 *   the link pins; the person is looked up by name, their identity fetched
 *   (signed by the server) and compared with the link. Since 17g-3b a link's
 *   server part may name a server this one links with: the person is looked
 *   up there, under that server's alias here, and their keys checked under
 *   its key (ContactLink.h resolveServer()). A match starts a conversation
 *   verified from the first message (or verifies the one there is, or accepts
 *   their held request); a mismatch shows the red pop-up and nothing is sent.
 * - The quiet banner and the header's "Not verified" / "Verified" over the
 *   open conversation; the banner dismissed per conversation (sync item
 *   hint:<userId>, FirstContactStore).
 * - Requests held by "Only accept direct messages from verified contacts":
 *   Verify to accept opens the safety words of the request's identity;
 *   matching accepts.
 *
 * Comparing words in a call is DmCallController's; the request gate itself is
 * DmSessionController's (it holds the requests).
 */

#pragma once

#include "src/network/ContactLink.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <optional>

class ChatPage;
class ContactLinkDialog;
class UsersTreeModel;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; struct ServerAddress; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class DmSessionController;
    class DmMessageController;
    class DmConversationController;

    /**
     * @class FirstContactController
     * @brief Contact links, the unverified banner and held requests.
     */
    class FirstContactController : public QObject {
        Q_OBJECT
    public:
        /** @brief The server this client is on, as saved: its host and port, and the identity key pinned for it. */
        struct Server {
            QString host;
            quint16 port = 0;
            QByteArray pinnedKey;
        };

        FirstContactController(session::ClientSession* session, DmSessionController* sessions, DmMessageController* messages,
                               DmConversationController* conversations, network::SocketManager* socket,
                               UsersTreeModel* members, ChatPage* page, ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /** @brief Where the current server is read from (AppController knows the saved servers). */
        void setServerSource(std::function<std::optional<Server>()> source) { server_ = std::move(source); }

        /** @brief Where this server's name comes from (its saved entry): the label of one's own link (17g-3b). */
        void setHomeName(std::function<QString()> homeName) { homeName_ = std::move(homeName); }

        /** @brief Wires the banner, the header, the list's held rows and the stores. */
        void connectSignals();

        /** @return This account's contact link; empty while its identity or the server's key is not known. */
        QString ownLink() const;

        /**
         * @brief A linked server's person's contact link (17g-3b), for "Copy contact link": only once they are
         *        verified (safety words, a call or a link), labelled with their server's alias here.
         * @return It; empty while they are not verified, or their name or server is not known.
         */
        QString linkFor(const QString& peer) const;

        /**
         * @brief For New message (17g-3b): a contact link by server key whose server part names neither this server
         *        nor one it links with.
         * @return The link's label then; empty otherwise (no link, the 17b form, or a server known here).
         */
        QString notLinkedLabel(const QString& linkText) const;

        /** @brief Opens "Share your contact". */
        void openShare();

        /**
         * @brief Opens a contact link: checked, then the pop-up that says how it went.
         *
         * Before the sign-in has finished, it waits for it.
         */
        void openLink(const QString& text);

        /** @brief Opens the link that came before the sign-in finished, if one did. */
        void openQueued();

        /** @brief Opens the safety words of a request held until verified. */
        void verifyHeld(const QString& userId);

        /** @brief Shows the banner and the header's verification for the open conversation. */
        void refresh();

        /** @brief Forgets what waits: a link not opened yet, checks under way. */
        void reset();

    signals:
        /** @brief A link was checked, for the UI harness and the log: the state its pop-up shows. */
        void linkChecked(int state);

    private:
        /** @brief What a fetched identity is for. */
        enum class Check { Link, Held };

        /** @brief A link being opened. */
        struct PendingLink {
            network::ContactLink link;
            QString userId;
            QPointer<ContactLinkDialog> dialog;
            bool remote = false;   ///< On a linked server (17g-3b): looked up there, userId empty until it answers.
            QString alias;         ///< That server's alias here.
        };

        /** @brief openLink(); @p mayWait lets a link wait for the linked servers once, when they are not known yet. */
        void openLinkNow(const QString& linkText, bool mayWait);
        /** @brief Holds a link until PEERS came (serversChanged), 10 s at most, then opens it again (17g-3b). */
        void waitForPeers(const QString& linkText);
        void stopWaitingForPeers();
        void resumeAfterPeers();

        void onIdentityFetched(const QString& userId, const QByteArray& dhPublicKey, const QByteArray& signPublicKey);
        void onIdentityFailed(const QString& userId);
        void finishLink(const QByteArray& dhPublicKey, const QByteArray& signPublicKey);
        void onRemoteLinkChecked(const QString& name, const QString& alias, int outcome, const QString& peer,
                                 const QByteArray& dhPublicKey, const QByteArray& signPublicKey);
        /** @brief The keys matched the link: verified (a held request accepted, a conversation opened) or asked first. */
        void finishMatched(const PendingLink& pending, const QString& peer, const QByteArray& dhPublicKey,
                           const QByteArray& signPublicKey);
        /** @brief Keeps a contact link's server part beside a linked server's person's pin (17g-3b); a failure only logs. */
        void rememberLinkServer(const QString& peer, const QString& serverFpHex);
        /** @return The servers this one links with, as a link's server part is compared with them. */
        static QList<network::contact::KnownServer> knownServers();
        void showHeldWords(const QString& userId, const QByteArray& dhPublicKey, const QByteArray& signPublicKey);
        QString userIdOf(const QString& username) const;
        /** @return A linked server's person's name as the nudge says it: their username alone (17g-2b). */
        QString nudgeName(const QString& userId) const;

        QString shownName(const QString& userId) const;
        bool ready() const;

        session::ClientSession* session_;
        DmSessionController* sessions_;
        DmMessageController* messages_;
        DmConversationController* conversations_;
        network::SocketManager* socket_;
        QPointer<UsersTreeModel> members_;
        QPointer<ChatPage> page_;
        ui::IUserPrompts* prompts_;
        std::function<std::optional<Server>()> server_;
        std::function<QString()> homeName_;

        std::optional<PendingLink> link_;   ///< The link being checked, one at a time.
        QString queuedLink_;                ///< A link that came before the sign-in finished.
        QHash<QString, Check> checks_;      ///< Identities asked for, by user id, and why.
        QString peersWaitLink_;             ///< A link waiting for the linked servers (17g-3b).
        QMetaObject::Connection peersWait_;
        quint64 peersWaitRound_ = 0;
    };

}
