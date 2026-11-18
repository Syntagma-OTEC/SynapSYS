/**
 * @file ChatPage.h
 * @brief The main window's page for a login: channels and conversations, messages, members.
 * @author SashexSRB
 *
 * Down the left, the server's header, the tabs choosing between its
 * channels and the direct conversations, the list they choose, and the
 * logged-in account at the foot; in the middle what is open, under a bar
 * naming it: the messages and the composer, or what a channel of another
 * kind shows; on the right the members. The page lays all of that out; what
 * any of it does is the controllers', which reach the widgets through
 * form(). How wide the side columns are, and when they fold away for a
 * narrow window, is ChatColumns'.
 */

#pragma once

#include "src/model/ChannelType.h"

#include <QHash>
#include <QWidget>

class ChannelBar;
class ChannelTreeView;
class CommandForm;
class NoticeBar;
class ChannelPlaceholder;
class QFrame;
class QLabel;
class QPushButton;
class QBoxLayout;
class QHBoxLayout;
class SearchPanel;
class InboxPanel;
class PinsPanel;
class ThreadListPanel;
class PanelButton;
class QStackedWidget;
class QToolButton;
class MediaDock;
class SelfPanel;
class SoundQueue;
class VoiceConnectedPanel;
class VoiceRoomsPanel;
class RoomSharePanel;
class StreamPanel;
class DmCallPanel;
class StreamSide;
class ServerHeader;
class ChannelTreeView;
class SidebarSwitch;
class SwitchingPanel;
class ServerColumn;
class SwitchingRows;
class PersonalList;
class ThreadPanel;
class DocsView;
class ListView;
class MediaView;
class CalendarView;
class SchedulingView;
class ForumView;
class RulesView;
class RolesView;
class RequestsView;
class FriendsView;
class MessagesList;
class HubList;
class HubView;

namespace synapsys::ui {
    class ChatColumn;
    class ChatColumns;
    class ComposerNotice;
    enum class ModerationTone;
}

namespace Ui {
class ChatPage;
}

/**
 * @class ChatPage
 * @brief The chat, as one page of the main window.
 */
class ChatPage : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Builds the page and its left column.
     * @param parent Parent widget.
     */
    explicit ChatPage(QWidget* parent = nullptr);

    /** @brief Releases the generated form. */
    ~ChatPage() override;

    /** @return The Designer form, whose widgets the controllers work with. */
    Ui::ChatPage* form() const { return ui_; }

    /** @return The server's name and settings, at the top of the left column. */
    ServerHeader* serverHeader() const { return serverHeader_; }

    /** @return The favourite channels, above the channel list; hidden while there are none. */
    ChannelTreeView* favouritesTree() const { return favouritesTree_; }

    /** @return The tabs choosing channels or conversations. */
    SidebarSwitch* sidebarSwitch() const { return sidebarSwitch_; }

    /** @return The Personal tab's list of notebooks. */
    PersonalList* personalList() const { return personalList_; }

    /** @return The Messages tab's card: New message, Requests and the conversations (17g-2b). */
    MessagesList* messagesList() const { return messagesList_; }

    /** @return The Requests view (17g-2b), a middle page. */
    RequestsView* requestsView() const { return requestsView_; }

    /** @return The Friends page (17h), a middle page. */
    FriendsView* friendsView() const { return friendsView_; }

    /** @brief Shows the Friends page in the middle (17h). */
    void showFriends();

    /** @return Whether the Friends page is the middle page (17h). */
    bool isFriendsShown() const;

    /** @return The Hubs tab's page of the left column (17g-5). */
    HubList* hubList() const { return hubList_; }

    /** @return An open hub channel's middle page (17g-5). */
    HubView* hubView() const { return hubView_; }

    /** @brief Shows the open hub channel in the middle. */
    void showHub();

    /** @return Whether a hub channel is the middle page. */
    bool isHubShown() const;

    /** @brief Shows the Requests view in the middle (17g-2b). */
    void showRequests();

    /** @return Whether the Requests view is the middle page. */
    bool isRequestsShown() const;

    /** @return The logged-in account, at the foot of the left column. */
    SelfPanel* selfPanel() const { return selfPanel_; }

    /** @brief A voice channel's rooms, above its chat; shown only for a voice channel. */
    VoiceRoomsPanel* voiceRooms() const { return voiceRooms_; }
    RoomSharePanel* roomShare() const { return roomShare_; }
    /** @brief A streaming channel's streams, over its chat. */
    StreamPanel* streamPanel() const { return streamPanel_; }

    /** @return A DM call over its conversation; DmCallController shows it. */
    DmCallPanel* dmCallPanel() const { return dmCallPanel_; }

    /** @return A streaming channel's People and Chat, in the members list's place while one is open. */
    StreamSide* streamSide() const { return streamSide_; }

    /**
     * @brief Lends a channel call's panels (the voice rooms, the watched room screen, the streams) to another page's
     *        @p layout at @p index, in their order and with their shares of the height, so a Plexus Hub's call channel
     *        shows the same page as a channel's (17h-fix); nullptr gives them back over the chat here.
     */
    void placeCallPanels(QBoxLayout* layout, int index);

    /** @return Whether the call panels are lent to another page. */
    bool callPanelsLent() const { return callPanelsLent_; }

    /** @brief Above one's own panel while in a call. */
    VoiceConnectedPanel* voiceConnected() const { return voiceConnected_; }

    /** @brief What plays, for the whole login: a media channel's dock, a message's card and the sidebar show it. */
    SoundQueue* sounds() const { return sounds_; }

    /** @brief The sidebar's bar for it, above one's own panel, shown while one is away from where it plays. */
    MediaDock* sideDock() const { return sideDock_; }

    /** @brief Whether a message's card shows the sound playing, so the sidebar need not. */
    void setSoundInCard(bool shown);
    bool soundInCard() const { return soundInCard_; }

    /** @return The bar naming what the middle shows. */
    ChannelBar* channelBar() const { return channelBar_; }

    /** @return The bar for a notice across the top of the conversation; hidden until one is shown. */
    NoticeBar* noticeBar() const { return noticeBar_; }

    /**
     * @brief Shows or hides the gap banner over a kept conversation (17d-2): entries of another
     *        device of the account the server has not handed over yet. Never closes the composer.
     */
    void setSyncGapShown(bool shown);

    /** @return The gap banner, for the UI harness. */
    QFrame* syncGapBanner() const { return syncGapBanner_; }

    /**
     * @brief Shows or hides the quiet "Not verified yet" banner over a conversation (17b, board UnverifiedBanner).
     * @param peerName Who it is with: shown as text.
     */
    void setFirstContactShown(bool shown, const QString& peerName = QString(), bool remote = false);

    /** @return The unverified banner, for the UI harness. */
    QFrame* firstContactBanner() const { return firstContactBanner_; }

    /** @brief What the key log banner over a conversation says (17b-2). */
    enum class KeyLogBanner {
        Hidden,
        Alarm,          ///< Red, board KeyLogAlarm: the log contradicts itself.
        CannotVerify    ///< Amber: a head has waited too long for its proof.
    };

    /**
     * @brief Shows the key log banner over a conversation, or hides it: never dismissible.
     * @param peerName For the alarm, the conversation whose head disagreed, shown as text; empty when this device
     *        found it itself.
     * @param serverName For the alarm about a linked server's log (17g-2): its alias here; empty for this server's.
     */
    void setKeyLogBanner(KeyLogBanner banner, const QString& peerName = QString(), const QString& serverName = QString());

    /** @brief The red alarm (board KeyLogAlarm), or nothing. */
    void setKeyLogAlarmShown(bool shown, const QString& peerName = QString()) {
        setKeyLogBanner(shown ? KeyLogBanner::Alarm : KeyLogBanner::Hidden, peerName);
    }

    /** @return What the key log banner says, for the UI harness. */
    KeyLogBanner keyLogBanner() const { return keyLogBanner_; }

    /** @return The key log alarm, for the UI harness. */
    QFrame* keyLogAlarm() const { return keyLogAlarm_; }

    /** @brief Shows the messages and the composer in the middle: a text channel, a conversation, or nothing open. */
    void showMessages();

    /**
     * @brief Puts a notice where the composer is: why it is closed, and until when.
     * @param tone Locked, TimedOut, Blocking or BlockedBy.
     * @param text Plain text.
     * @param action A button's words, such as Unblock; none when empty.
     */
    void setComposerNotice(synapsys::ui::ModerationTone tone, const QString& text, const QString& action = QString());

    /** @return The notice in the composer's place, for its button's clicks. */
    synapsys::ui::ComposerNotice* composerNotice() const { return composerNotice_; }

    /** @brief The composer back in place of the notice. */
    void clearComposerNotice();

    /** @return The form a command is filled in on, in the composer's place while one is open. */
    CommandForm* commandForm() const { return commandForm_; }

    /** @brief Shows the command form in the composer's place, or the composer again. */
    void setCommandFormShown(bool shown);

    /** @brief Shows what a channel of kind @p type shows in the middle, in place of messages. */
    void showChannelView(synapsys::model::ChannelType type);

    /** @return Whether the middle shows the messages, not another kind of channel. */
    bool showsMessages() const;

    /** @return The rules channel's page, in the middle while it is open. */
    RulesView* rulesView() const { return rulesView_; }
    RolesView* rolesView() const { return rolesView_; }

    /** @return A forum's list of posts, in the middle while it is open. */
    ForumView* forumView() const { return forumView_; }

    /** @return A docs channel's pages, in the middle while it is open. */
    DocsView* docsView() const { return docsView_; }

    /** @return A list's items, in the middle while it is open. */
    ListView* listView() const { return listView_; }

    /** @return A media channel's gallery and viewer, in the middle while it is open. */
    MediaView* mediaView() const { return mediaView_; }

    /** @return A calendar's month, week or agenda, in the middle while it is open. */
    CalendarView* calendarView() const { return calendarView_; }

    /** @return My calendar's view: one of its own, so a calendar channel's is never shared with it. */
    CalendarView* myCalendarView() const { return myCalendarView_; }

    /** @brief Shows My calendar in the middle, as a calendar channel is shown. */
    void showMyCalendar();

    /**
     * @brief While the app goes over to another saved server: the switch's words in the middle, stand-ins for the channels.
     * @param back "Back to Syntagma"; empty for no way back.
     */
    void showSwitching(const QString& title, const QString& line, const QString& back);

    /** @brief The other server is in: the channel list and the middle are its own again. */
    void endSwitching();

    /** @return The switch's words in the middle, for its way back. */
    SwitchingPanel* switchingPanel() const { return switchingPanel_; }

    /** @return The saved servers' column at the window's left edge, shown when the switcher is set to it. */
    ServerColumn* serverColumn() const { return serverColumn_; }

    /**
     * @brief The switcher as a column of its own, or as the server header's menu.
     *
     * With the column, Personal is at its foot instead of among the sidebar's tabs,
     * and the header keeps Disconnect where the menu's button would be.
     */
    void setServerColumnShown(bool shown);

    /** @return A scheduling channel's poll, in the middle while it is open. */
    SchedulingView* schedulingView() const { return schedulingView_; }

    /**
     * @brief Shows the open thread in the middle, in place of what its channel shows there, or puts it
     *        back beside it. A forum post's replies are read where its list was.
     */
    void setThreadInMiddle(bool middle);

    /** @return Whether an open thread shows in the middle. */
    bool isThreadInMiddle() const { return threadInMiddle_; }

    /**
     * @brief Puts a panel of the open channel's in the members list's place, or the list back.
     *
     * The search and an open thread still come over it, and it comes back when they go.
     *
     * @param panel One of the page's own panels; nullptr for the members list.
     */
    void setSidePanel(QWidget* panel);

    /** @brief Adds a panel setSidePanel() can show; the page takes it. */
    void addSidePanel(QWidget* panel);

    /** @return The panel in the members list's place; nullptr while it is the list. */
    QWidget* sidePanel() const { return sidePanel_; }

    /** @return The control over the members list that opens the pinned messages. */
    QToolButton* pinsButton() const { return pinsButton_; }

    /** @return The pinned messages, in the members list's place while they are open. */
    PinsPanel* pinsPanel() const { return pinsPanel_; }

    /** @brief Shows the pinned messages where the members list is, or what was there again. */
    void showPins(bool shown);

    /** @return Whether the pinned messages are shown instead of the members list. */
    bool isPinsShown() const;

    /** @return The control over the members list that opens the search. */
    QToolButton* searchButton() const { return searchButton_; }

    /** @return The search, in the members list's place while it is open. */
    SearchPanel* searchPanel() const { return searchPanel_; }

    /** @brief Shows the search where the members list is, or the list again. */
    void showSearch(bool shown);

    /** @return Whether the search is shown instead of the members list. */
    bool isSearchShown() const;

    /** @return The control over the members list that opens the inbox; it carries how many pings are new. */
    PanelButton* inboxButton() const { return inboxButton_; }

    /** @return The inbox, in the members list's place while it is open. */
    InboxPanel* inboxPanel() const { return inboxPanel_; }

    /** @brief Shows the inbox where the members list is, or what was there again. */
    void showInbox(bool shown);

    /** @return Whether the inbox is shown instead of the members list. */
    bool isInboxShown() const;

    /** @return The control over the members list that lists the open channel's threads. */
    QToolButton* threadsButton() const { return threadsButton_; }

    /** @return The channel's threads, in the members list's place while they are open. */
    ThreadListPanel* threadListPanel() const { return threadListPanel_; }

    /** @brief Shows the channel's threads where the members list is, or what was there again. */
    void showThreadList(bool shown);

    /** @return Whether the list of threads is shown instead of the members list. */
    bool isThreadListShown() const;

    /** @return The open thread, in the members list's place while it is open. */
    ThreadPanel* threadPanel() const { return threadPanel_; }

    /**
     * @brief Shows the open thread where the members list is, or the list again.
     *
     * The search goes over it while it is open, and closing the search
     * comes back to it.
     */
    void showThread(bool shown);

    /** @return Whether a thread is open, shown or under the search. */
    bool isThreadShown() const { return threadShown_; }

    /**
     * @brief Adds an icon button to the controls over the members list.
     * @param svg The glyph, as a resource path.
     * @param objectName The button's object name.
     * @return The button, after the ones already there; the caller sets its tooltip.
     */
    QToolButton* addControl(const QString& svg, const QString& objectName);

    /** @return The card holding the controls, what their popups hang from. */
    QWidget* controls() const { return controls_; }

    /** @return The side columns: their widths, and whether they are folded away. */
    synapsys::ui::ChatColumns* columns() const { return columns_; }

    /** @brief Says whether any channel has something unread, for the dot on the folded channels' button. */
    void setChannelsUnread(bool unread);

signals:
    /** @brief Whether a card shows the sound changed: where its bar goes may change with it. */
    void soundPlacementChanged();

    /** @brief The unverified banner's Compare. */
    void firstContactCompareClicked();

    /** @brief The unverified banner's cross: dismissed for this conversation. */
    void firstContactDismissClicked();

    /** @brief The key log alarm's Details. */
    void keyLogAlarmDetailsClicked();

    /** @brief The Requests view became the middle page, or stopped being it (17g-2b). */
    void requestsShownChanged(bool shown);

    /** @brief A hub channel became the middle page, or stopped being it (17g-5). */
    void hubShownChanged(bool shown);

    /** @brief The Friends page became the middle page, or stopped being it (17h). */
    void friendsShownChanged(bool shown);

protected:
    /** @brief Re-reads the form's text after a language switch. */
    void changeEvent(QEvent* event) override;

    /** @brief The unverified banner gives way while the conversation's call shows (its panel compares the words). */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /** @brief Puts the header and the tabs above the lists, and the account panel under them. */
    void buildSidebar();

    /** @brief Puts the card of channel controls above the members list. */
    void buildControls();

    /** @brief Re-reads the controls' tooltips. */
    void retranslateControls();

    /** @brief Puts the members list, the search and the open thread on pages of the right-hand column. */
    void buildSearch();

    /** @brief Shows a page of the right-hand column, the column as wide as that page wants. */
    void showRight(QWidget* page);

    /** @brief Shows the search, the inbox, the pins or the threads, or what they came over again. */
    void showList(QWidget* panel, bool shown);

    /** @return Whether the search, the inbox, the pins or the threads are shown. */
    bool isListShown() const;

    /** @return What the right-hand column shows when none of those is up. */
    QWidget* restingPage() const;

    /** @brief Puts the bar naming what is open over the middle, and the middle's kinds on pages under it. */
    void buildMiddle();

    /** @brief Lines up the bars across the top: the server's header grows with its message, the others keep to one line. */
    void alignHeaders();

    /** @brief Puts the side columns in the row, with the edges that resize them and the buttons that open them folded. */
    void buildColumns();

    /** @brief Shows the bar's buttons for the columns that are folded. */
    void showFoldButtons(bool left, bool right);

    /** @brief The dot on the channels' button: something unread in a channel or a conversation. */
    void refreshUnreadMark();

    Ui::ChatPage* ui_;
    synapsys::ui::ChatColumn*  leftColumn_  = nullptr;
    synapsys::ui::ChatColumn*  rightColumn_ = nullptr;
    synapsys::ui::ChatColumns* columns_     = nullptr;
    bool            channelsUnread_ = false;
    int             conversationsUnread_ = 0;
    ServerHeader*   serverHeader_  = nullptr;
    SidebarSwitch*  sidebarSwitch_ = nullptr;
    QStackedWidget* sidebarPages_  = nullptr;
    PersonalList*   personalList_  = nullptr;   ///< The Personal tab's page of sidebarPages_.
    MessagesList*   messagesList_  = nullptr;   ///< The Messages tab's page of sidebarPages_ (17g-2b).
    RequestsView*   requestsView_  = nullptr;   ///< The Requests view's middle page (17g-2b).
    FriendsView*    friendsView_   = nullptr;   ///< The Friends page (17h).
    HubList*        hubList_       = nullptr;   ///< The Hubs tab's page of sidebarPages_ (17g-5).
    HubView*        hubView_       = nullptr;   ///< An open hub channel's middle page (17g-5).

    /** @brief The favourites above the channel list, one page of sidebarPages_ with it. */
    QFrame* channelsPage_ = nullptr;
    ChannelTreeView* favouritesTree_ = nullptr;
    SelfPanel*      selfPanel_     = nullptr;
    VoiceRoomsPanel*     voiceRooms_     = nullptr;
    RoomSharePanel*      roomShare_      = nullptr;
    StreamPanel*    streamPanel_   = nullptr;
    DmCallPanel*    dmCallPanel_   = nullptr;
    StreamSide*     streamSide_    = nullptr;
    VoiceConnectedPanel* voiceConnected_ = nullptr;
    SoundQueue*     sounds_        = nullptr;
    MediaDock*      sideDock_      = nullptr;
    bool            soundInCard_   = false;
    QWidget*        controls_      = nullptr;
    QHBoxLayout*    controlsRow_   = nullptr;
    QToolButton*    pinsButton_    = nullptr;
    QToolButton*    searchButton_  = nullptr;
    QToolButton*    threadsButton_ = nullptr;
    QStackedWidget* rightPages_    = nullptr;
    SearchPanel*    searchPanel_   = nullptr;
    PanelButton*    inboxButton_   = nullptr;
    InboxPanel*     inboxPanel_    = nullptr;
    PinsPanel*      pinsPanel_     = nullptr;
    ThreadListPanel* threadListPanel_ = nullptr;
    ThreadPanel*    threadPanel_   = nullptr;
    bool            threadShown_   = false;
    bool            threadInMiddle_ = false;
    ForumView*      forumView_     = nullptr;
    DocsView*       docsView_      = nullptr;
    ListView*       listView_      = nullptr;
    MediaView*      mediaView_     = nullptr;
    CalendarView*   calendarView_  = nullptr;
    CalendarView*   myCalendarView_ = nullptr;   ///< My calendar's; see myCalendarView().
    SchedulingView* schedulingView_ = nullptr;
    ChannelBar*     channelBar_    = nullptr;
    NoticeBar*      noticeBar_     = nullptr;
    QStackedWidget* middlePages_   = nullptr;

    /** @brief The page of each type shown as one page of its own (showChannelView()). */
    QHash<synapsys::model::ChannelType, QWidget*> typePages_;
    QWidget*        messagesPage_  = nullptr;
    SwitchingPanel* switchingPanel_ = nullptr;
    SwitchingRows*  switchingRows_  = nullptr;
    ServerColumn*   serverColumn_   = nullptr;
    synapsys::ui::ComposerNotice* composerNotice_ = nullptr;
    QFrame* syncGapBanner_ = nullptr;
    QFrame* keyLogAlarm_ = nullptr;
    QLabel* keyLogAlarmIcon_ = nullptr;
    QLabel* keyLogAlarmTitle_ = nullptr;
    QLabel* keyLogAlarmText_ = nullptr;
    QPushButton* keyLogAlarmDetails_ = nullptr;
    QString keyLogAlarmPeer_;
    QString keyLogAlarmServer_;   ///< The linked server the alarm is about (17g-2); empty for this one.
    KeyLogBanner keyLogBanner_ = KeyLogBanner::Hidden;
    QFrame* firstContactBanner_ = nullptr;
    QPushButton* firstContactDismiss_ = nullptr;   ///< The banner's cross; hidden for a linked server's person (17g-2b).
    bool firstContactRemote_ = false;              ///< The banner shows the stronger nudge for a linked server's person.
    QLabel* firstContactIcon_ = nullptr;
    QLabel* firstContactText_ = nullptr;
    QPushButton* firstContactCompare_ = nullptr;
    QString firstContactPeer_;
    bool firstContactWanted_ = false;   ///< Asked for; shown unless the conversation's call is up.
    QLabel* syncGapIcon_ = nullptr;
    QLabel* syncGapText_ = nullptr;
    bool            composerWanted_ = true;   ///< False in an announcements channel, which has no composer.
    bool            noticeWanted_ = false;    ///< A time-out or lock closes the composer; see setComposerNotice().
    CommandForm*    commandForm_ = nullptr;
    bool            formWanted_ = false;      ///< A command is being filled in; see setCommandFormShown().

    /** @brief The composer or its notice, whichever applies, when the channel has a composer. */
    void refreshComposer();

    /**
     * @brief Moves the chat (the messages, the typing line, the composer and what takes its place) onto the
     *        streaming column's Chat tab, or back under what the middle shows; the column comes and goes with it.
     */
    void setChatBeside(bool beside);

    /** @brief The messages' page in the middle, its composer wanted; showMessages() without moving the chat. */
    void showMessagesPage();
    bool chatBeside_ = false;
    bool callPanelsLent_ = false;   ///< placeCallPanels(): on another page.
    ChannelPlaceholder* placeholder_ = nullptr;
    RulesView*      rulesView_     = nullptr;
    RolesView*      rolesView_     = nullptr;
    QWidget*        sidePanel_     = nullptr;   ///< In the members list's place; nullptr for the list.
};
