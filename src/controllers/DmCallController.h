#pragma once

#include "src/voice/engine/VoiceEngine.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QStringList>
#include <QObject>
#include <QPointer>

#include <functional>

class ChatPage;
class IncomingCallCard;
class QTimer;
class StreamWindow;
class UsersTreeModel;
struct VoiceFace;
struct StreamView;

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class IUserPrompts; class RingSound; }

namespace synapsys::controller {

    class VoiceController;
    class DmConversationController;
    class DmMessageController;

    /**
     * @class DmCallController
     * @brief Calls in direct messages (boards DMCallIncoming, DMCallVoice, DMCallVideo, DMCallRules).
     *
     * The caller's device makes the call's id and its 32-byte key and sends
     * them in a ring, sealed in the conversation (DmMessageController::
     * sendCallSignal); the answer, a refusal, a cancel and the end go the same
     * way. The server only gives each of the two a ticket for their room
     * (VoiceController::joinDm) and never has the key.
     *
     * A ring rings for 45 seconds. One that arrives later than that (from the
     * mailbox, say) never rings: it becomes a missed call. Each call leaves one
     * line in the conversation when it is over (DmMessageController::recordCall).
     * One call at a time: accepting or starting one leaves any other.
     *
     * People are DM store keys here (PeerRef.h); the engine and the call views
     * get their numbers (peer::numericId()). With someone on a linked server
     * (17g-4) the caller picks whose server hosts the call (callpeers::
     * chooseHost(): this server's flags from the login, theirs from PEERS) and
     * the ring says it (host: caller|callee); each side asks its own server for
     * a ticket "here" or "there" accordingly.
     */
    class DmCallController : public QObject {
        Q_OBJECT

    public:
        /** @brief How long a ring lasts before it counts as missed, or not answered. */
        static constexpr int kRingMs = 45'000;

        /** @brief How long the other side may be gone from the room before the call counts as over. */
        static constexpr int kGoneMs = 20'000;

        DmCallController(VoiceController* voice, DmMessageController* messages, DmConversationController* conversations,
                         ChatPage* page, UsersTreeModel* members, session::ClientSession* session,
                         ui::IUserPrompts* prompts, QObject* parent = nullptr);
        ~DmCallController() override;

        void connectSignals();

        /** @brief Calls @p peer (a DM store key); @p video starts with the camera on. Calling the one who rings answers them. */
        void call(const QString& peer, bool video);

        /** @brief What this server offers for calls with linked servers' people (the login profile's calls, 17g-4). */
        void setOwnCallFlags(voice::callpeers::Flags flags);

        /** @return Where a call with @p peer, someone on a linked server, would live; None when it cannot be made. */
        voice::callpeers::Host hostFor(const QString& peer) const;

        /** @brief Pictures came in or were decoded: the ring card and the call are drawn again if theirs changed. */
        void picturesChanged();

        /** @brief Answers the call that rings; @p withCamera turns the camera on. */
        void accept(bool withCamera);
        void decline();

        /** @brief Ends the call, or cancels it while it rings at the other end. */
        void hangUp();

        /** @brief Where a channel's name comes from, for "Accepting leaves Lounge". */
        void setChannelNames(std::function<QString(quint64)> names) { channelNames_ = std::move(names); }

        /** @brief Where the safety words of a conversation come from (17b); empty when no keys are pinned. */
        void setSafetyWords(std::function<QStringList(const QString&)> words) { safetyWords_ = std::move(words); }

        /** @brief Marks a conversation verified after They match in the call (17b). */
        void setVerifier(std::function<bool(const QString&)> verify) { verifier_ = std::move(verify); }

        /** @brief The keys pinned for a conversation (its words are of them), compared again at They match; empty when none. */
        void setPinnedKeys(std::function<QByteArray(const QString&)> keys) { pinnedKeys_ = std::move(keys); }

        /** @brief Opens or closes "Compare safety words" in the call, telling the other side when it opens (17b). */
        void toggleCompare();

        /** @return The person (store key) of the call going on or ringing out; empty for none. */
        QString peer() const { return call_.peer; }

    signals:
        /** @brief The settings button: Voice and video. */
        void voiceSettingsRequested();

        /** @brief The other side answered a call this device made. */
        void peerAnswered();

        /** @brief The other side declined or ended the call; this device leaves it next. */
        void peerEnded();

    private:
        /** @brief A call this device is in, or rings out. */
        struct Call {
            QString peer;         ///< Their store key.
            QString id;           ///< 32 hex digits, the caller's.
            QByteArray key;       ///< 32 bytes, the caller's.
            bool video = false;   ///< This side starts with its camera on.
            bool outgoing = false;
            bool answered = false;
            bool seenPeer = false;  ///< The other side was in the room at some point.
            bool hostedHere = true; ///< Across servers: this server hosts it.
            bool joinLater = false; ///< Across servers: the ticket was refused while ringing out; asked again at the answer.
            QElapsedTimer since;    ///< From the answer.
        };

        /** @brief A ring this device has not answered yet. */
        struct Offer {
            QString peer;
            QString id;
            QByteArray key;
            bool video = false;
            QElapsedTimer since;
            bool hostedHere = true;  ///< Across servers: the ring says this side's server hosts it.
        };

        void onSignal(const QString& from, const QJsonObject& signal, qint64 sentAtMs);

        /**
         * @brief Another device of one's own sent a call signal to @p peer (its copy, linked devices).
         *
         * An answer or a refusal of the ring this device shows means it was taken
         * there: the card and the ring go, without a missed-call line.
         */
        void onOwnSignal(const QString& peer, const QJsonObject& signal);
        void onRing(const QString& from, const QString& id, const QByteArray& key, bool video, qint64 atMs, bool hostedHere);
        void onVerifyCall(const QString& from, const QString& nonce);
        void closeCompare();
        void send(const QString& peer, const QString& type, const QString& id, const QJsonObject& more = {});
        void line(const QString& peer, const QString& outcome, bool byMe);

        /** @brief This side's end of the call, said or not: timers, the room, the window, the panel. */
        void finish();
        void dismissOffer();

        /** @brief The ring in as it is seen and heard: the card and the ring tone; neither while the app lock is up. */
        void presentOffer();

        /** @brief Notes @p id as handled, so a ring that comes again with it is dropped. */
        void remember(const QString& id);

        /** @brief The voice controller let go of the DM call: left from elsewhere (the left panel), or lost. */
        void onVoiceLeft(const QString& peer, bool lost);

        /** @brief The ticket of a call across servers was refused (VoiceController::dmRefused). */
        void onVoiceRefused(const QString& peer, const QString& error, const QString& message);

        void refresh();
        void refreshBar();
        void refreshPanel();
        void refreshLeftPanel();
        void updateWatched();

        VoiceFace faceOf(const QString& key) const;
        QString nameOf(const QString& key) const;

        /** @return The number the engine and the views name the call's other person by; 0 for none. */
        quint64 peerNumber() const;
        /** @return This account's store key. */
        QString ownKey() const;
        /** @return How a linked server's person's server is named in a line: its alias here, or "their server". */
        QString serverOf(const QString& peer) const;
        /** @return A linked server's person's server's alias here; empty when not known. */
        QString aliasOf(const QString& peer) const;
        /** @return The ring card's note: what accepting would end or leave; empty for nothing. */
        QString acceptNote() const;
        QVector<StreamView> tiles() const;

        void openGoLive();
        void showPeerMenu(quint64 userId, const QPoint& globalPos);
        void openWindow(bool fullScreen);

        VoiceController* voice_;
        DmMessageController* messages_;
        DmConversationController* conversations_;
        QPointer<ChatPage> page_;
        UsersTreeModel* members_;
        session::ClientSession* session_;
        ui::IUserPrompts* prompts_;

        Call call_;
        Offer offer_;
        QTimer* ringTimer_ = nullptr;   ///< This side's ring out.
        QTimer* offerTimer_ = nullptr;  ///< The ring in.
        QTimer* goneTimer_ = nullptr;   ///< The other side out of the room.
        QTimer* tick_ = nullptr;        ///< Clocks on the card, the panel, the left panel.
        IncomingCallCard* card_ = nullptr;
        QString cardAvatar_;  ///< The picture the ring card was last given: drawn again only when it changes.
        ui::RingSound* ring_ = nullptr;
        QPointer<StreamWindow> window_;
        bool cameraPending_ = false;    ///< The camera goes on once the room is joined.
        bool switching_ = false;        ///< Joining a room: the voice controller leaving the last one ends nothing.
        int lastLevel_ = 1;
        std::function<QString(quint64)> channelNames_;
        voice::callpeers::Flags ownFlags_;  ///< This server's, from the login (17g-4).
        QStringList handled_;           ///< Call ids already dealt with, so a ring that repeats one is dropped.

        // Comparing safety words in the call (17b).
        std::function<QStringList(const QString&)> safetyWords_;
        std::function<bool(const QString&)> verifier_;
        std::function<QByteArray(const QString&)> pinnedKeys_;
        QStringList compareWords_;      ///< The call's words, read once per call.
        QByteArray compareKeys_;        ///< The pinned keys those words are of.
        QString compareWordsFor_;       ///< The call id they were read for.
        bool compareOpen_ = false;      ///< The panel is open.
        bool compareAsked_ = false;     ///< The other side opened it.
        QString compareNonce_;          ///< The last opening's nonce, sent or received.
    };

}
