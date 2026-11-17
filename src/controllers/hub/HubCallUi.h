/**
 * @file HubCallUi.h
 * @brief The screens of hub calls (17g-6c, protocol 67): who is in each voice and streaming channel's call under its row
 *        in the Hubs list, the hub voice page (the local voice channel's rooms panel with the lobby alone, and a shared
 *        screen while one watches it), the hub streaming page (the local streaming panel), the call panel at the foot of
 *        the left column, the moderator's menu on a participant, and what a refused or ended call says; 17h-fix: a
 *        streaming channel's Join voice and Start streaming in the header, and the channel page's own call panels (the
 *        rooms, the streams with the chat in the right column's People/Chat, windows and theatre) instead of copies.
 *
 * Reads VoiceController (the call) and HubController (names, pictures, ranks) and draws; what is clicked goes back to
 * VoiceController. Owned by HubUiController.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/VoiceController.h"
#include "src/controllers/hub/HubWire.h"
#include "src/ui/components/elements/Sidebar/HubList.h"
#include "src/ui/components/elements/Voice/StreamPanel.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

#include <functional>

class ChatPage;
class QMenu;

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class HubController;
    class StreamViewController;

    /**
     * @class HubCallUi
     * @brief Shows hub calls and passes on what is clicked; holds only how this device shows the streams.
     */
    class HubCallUi : public QObject {
        Q_OBJECT
    public:
        /** @brief What a server offers for calls with linked servers' people (the login profile's own calls). */
        struct Flags {
            bool host = false;    ///< It has voice (LiveKit).
            bool relay = false;   ///< It has a relay for its members' media.
        };

        HubCallUi(HubController* hubs, VoiceController* voice, ChatPage* page, session::ClientSession* session,
                  ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /** @brief Connects everything; call once. */
        void connectSignals();

        /** @brief This server's name, for the notes. */
        void setHomeName(std::function<QString()> homeName) { homeName_ = std::move(homeName); }

        /** @brief Logged in (again): every hub's calls are asked for anew as its list comes. */
        void onConnected() { listed_.clear(); }

        /**
         * @brief The channel page's streaming controller (17h-fix): it draws a hub streaming call's windows, theatre and
         *        Start streaming's menu from this controller as its HubSource. Call before connectSignals().
         */
        void setStreamView(StreamViewController* streamView);

        /** @brief The general words for an error code (MessageController::getErrorMessage), for those without words here. */
        void setErrorText(std::function<QString(const QString&)> errorText) { errorText_ = std::move(errorText); }

        /** @brief This server's own call flags, as the login profile said them. */
        void setOwnFlags(Flags flags);

        /** @return Who is in a call channel's call, as the Hubs list's rows under it show them. */
        QVector<HubList::CallPerson> peopleOf(const QString& hubKey, const QString& channelId) const;

        /**
         * @return Why a hub's calls cannot be joined from here: "Voice in <hub> needs <server> to relay calls." and the like;
         *         empty when they can.
         */
        QString blockedWhy(const QString& hubKey) const;

        /** @brief A call channel of the hub was clicked in the list: its page, and for a voice channel the call joined. */
        void activate(const QString& hubKey, const QString& channelId);

        /** @brief The open hub channel changed: its call page, or none. */
        void showOpen();

        /** @return The menu of a participant of the open call channel, opened at @p globalPos; nullptr when nothing is offered. */
        QMenu* openPersonMenu(quint64 number, const QPoint& globalPos);

        /** @return Where this device's hub call is: "<channel> · <hub>"; empty for none. */
        QString callWhere() const { return voice_->inHubCall() ? whereOf(voice_->hubPlace()) : QString(); }

        /** @return The place of a hub's call channel; empty when there is no such joined call channel. */
        HubCallPlace placeOf(const QString& hubKey, const QString& channelId) const;

        /**
         * @brief A streaming channel's header (17h-fix), as a channel's: Join voice while only watching or outside, Start
         *        streaming, Grid/Focus tabs in the call; taken off when anything else is open. Call after the bar is set.
         */
        void refreshBar();

    signals:
        /** @brief Who is in a call channel's call changed: the Hubs list's rows under it follow. */
        void peopleChanged(const QString& hubKey, const QString& channelId);

        /** @brief The streaming page's settings button: Voice and video. */
        void voiceSettingsRequested();

        /** @brief The call panel was clicked: the call's hub channel is to be opened. */
        void openChannelRequested(const QString& hubKey, const QString& channelId);

    private:
        /** @brief One participant as the call views show them. */
        struct Face {
            hubwire::CallMember member;
            quint64 number = 0;       ///< Engine number, or a stand-in when their server's key is not known.
            QString name;             ///< "Mika", or "juno@kestrel".
            QString letter;
            QString pictureHash;
            bool you = false;
        };

        /** @return Who is in a call channel's call, named and numbered. */
        QVector<Face> facesOf(const HubCallPlace& place) const;

        /** @return @p face as the voice views take it. */
        VoiceFace voiceFace(const Face& face) const;

        /** @return Whether this device is in @p place's call and connected. */
        bool inCall(const HubCallPlace& place) const;

        void refreshPage();
        void refreshVoicePage(const HubCallPlace& place);
        void refreshStreamPage(const HubCallPlace& place);
        void refreshPanel();
        void refreshSpeaking();

        /** @brief Joins a hub call, its hub's servers asked for first (their keys name the people in it). */
        void join(const HubCallPlace& place, bool voice);

        /** @brief Asks the host for a hub's calls when they were not asked for on this connection. */
        void listCalls(const QString& hubKey, bool again = false);

        /** @brief Leaves the hub call when its hub or channel is gone, or this account is no longer in the hub. */
        void checkGone();

        /** @brief The pictures the open page's tiles show, at their sizes; and whose stream sound is heard. */
        void updateWatched();
        void applyStreamSound();

        /**
         * @brief The picker for a stream (a streaming channel) or a screen (a voice channel); from outside a streaming
         *        channel's call (17h-fix) it joins to watch and goes live once in, as a channel's Start streaming does.
         */
        void openGoLive(bool camera);



        /** @brief The streaming page's People tab, as a channel's. */
        void refreshSide(const QVector<Face>& faces);

        /** @return Who is live in @p place's call, as its tiles show them on this device. */
        QVector<StreamView> liveTiles(const HubCallPlace& place, const QVector<Face>& faces) const;

        /** @brief Says why the host refused something of the call. */
        void onRefused(const HubCallPlace& place, const QString& what, const QString& error);

        /** @brief Says why the call ended without this device asking. */
        void onEnded(const HubCallPlace& place, const QString& reason);

        /** @return The hub's and the channel's names: "<channel> · <hub>". */
        QString whereOf(const HubCallPlace& place) const;

        /** @return A hub's name; the channel's name. */
        QString hubName(const QString& hubKey) const;
        QString channelName(const HubCallPlace& place) const;

        QString homeName() const;
        QString text(const char* key) const;

        HubController* hubs_;
        VoiceController* voice_;
        QPointer<ChatPage> page_;
        session::ClientSession* session_;
        ui::IUserPrompts* prompts_;
        std::function<QString()> homeName_;
        std::function<QString(const QString&)> errorText_;
        Flags own_;
        QSet<QString> listed_;               ///< Hubs whose calls were asked for on this connection.
        QHash<QString, QString> shownPeople_; ///< Channel key -> what its rows under the list show, to say only changes.

        // How this device shows the open streaming call; forgotten when it leaves.
        bool focus_ = false;
        quint64 focused_ = 0;
        QSet<quint64> paused_;
        QString streamsOf_;                  ///< The call those belong to.
        QPointer<StreamViewController> streamView_;
        int lastLevel_ = 1;
    };
}
