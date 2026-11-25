/**
 * @file ChannelBar.h
 * @brief The bar over the middle of the chat: what is open there.
 * @author SashexSRB
 *
 * A channel by its kind's glyph and its name, a conversation by the name of
 * whoever it is with. The server's own message is under its name in the
 * left column, not here. While the window is too narrow for the side
 * columns, a button at either end opens the one folded away; when the bar
 * itself is too narrow for all it holds, the views to switch between and
 * "Today" go into a menu behind a "more" button, and a navigated channel
 * shows only its kind's glyph.
 */

#pragma once

#include "src/model/ChannelType.h"

#include <QStringList>
#include <QVector>
#include <QWidget>

class QLabel;
class QPushButton;
class QSpacerItem;
class QMenu;
class QToolButton;

namespace synapsys::ui { class ModerationChip; class TabStrip; }

/**
 * @class ChannelBar
 * @brief Says which channel or conversation the middle of the chat shows.
 */
class ChannelBar : public QWidget {
    Q_OBJECT
public:
    explicit ChannelBar(QWidget* parent = nullptr);

    /** @brief Shows a channel. */
    void setChannel(synapsys::model::ChannelType type, const QString& name);

    /** @return The open channel's name, as the bar shows it. */
    QString name() const { return name_; }

    /** @brief Shows a conversation with @p peerName. */
    void setConversation(const QString& peerName);

    /** @brief Shows a personal notebook: its name, and @p note (how many notes) after a line. */
    void setNotebook(const QString& name, const QString& note);

    /** @brief Shows My calendar: its name beside the calendar glyph; its views and navigator are set as a calendar's. */
    void setMyCalendar(const QString& name);

    /** @brief Shows the Requests view's header (17g-2b): the envelope, @p title, a line and @p note ("1 waiting · …"). */
    void setRequests(const QString& title, const QString& note);

    /**
     * @brief Shows the Friends page's header (17h, board FriendsList): the friends glyph, @p title, a line, the tabs
     *        (Online · n / All · n / Pending · n) with @p current marked, and "Add friend" at the right end.
     */
    void setFriends(const QString& title, const QStringList& tabs, int current);

    /** @return The Friends page's tabs, for the UI harness (17h). */
    QList<QPushButton*> friendTabs() const;

    /** @return "Add friend" (17h). */
    QPushButton* addFriendButton() const { return addFriend_; }

    /**
     * @brief A Plexus Hub channel (17g-5, board HubChannel): its glyph and name, a line, then the triquetra and
     *        "<hub> · hosted on [badge] <host>". No buttons of its own (17h-fix): the right column's controls act for a hub
     *        channel as for a home one.
     * @param announcement An announcement channel's glyph instead of the text channel's.
     * @param channel The channel's name.
     * @param hub The hub's name.
     * @param host The host's name as shown here.
     * @param hostKey The host's identity key, for its badge's color.
     * @param hostIcon The host's icon hash; empty for its letter.
     */
    void setHub(bool announcement, const QString& channel, const QString& hub, const QString& host, const QByteArray& hostKey,
                const QString& hostIcon);

    /**
     * @brief A hub's voice or streaming channel (17g-6c): its glyph; call after setHub().
     */
    void setHubCall(synapsys::model::ChannelType type);

    /** @return The hub chip's words as drawn (the badge as the host's name), empty without one; for the UI harness. */
    QString hubChipText() const;

    /** @return The Hub info button (17g-5); never shown since 17h-fix, as the three below. */
    QToolButton* hubInfoButton() const { return hubInfo_; }

    /** @return A hub channel's Pinned button (17g-6a, board HubChannel). */
    QToolButton* hubPinsButton() const { return hubPins_; }

    /** @return A hub channel's Threads button (17g-6a). */
    QToolButton* hubThreadsButton() const { return hubThreads_; }

    /** @return A hub channel's Search button (17g-6b). */
    QToolButton* hubSearchButton() const { return hubSearch_; }

    /**
     * @brief The "Carried by [S] home and [K] alias · end-to-end encrypted" chip after a linked server's person's name
     *        (17g-2b, board PlexusDM), after a line; empty @p alias for none. Cleared by every other set…().
     * @param home This server, as its saved entry names it.
     * @param alias Their server's alias here.
     */
    void setCarriedBy(const QString& home, const QString& alias);

    /** @return The chip's words as drawn (badges as the servers' names), empty without one; for the UI harness. */
    QString carriedByText() const;

    /** @brief Shows the "Conversation info" button (a linked server's person's profile panel, 17g-2b), or hides it. */
    void setInfoButton(bool shown);

    /** @return The "Conversation info" button. */
    QToolButton* infoButton() const { return info_; }

    /**
     * @brief Shows "New message" at the right end (17g-3b: while the Messages tab is chosen), or hides it. A primary
     *        button that never takes focus, so no ring stays after its pop-up closes.
     */
    void setNewMessageButton(bool shown);
    /** @return The "New message" button. */
    QPushButton* newMessageButton() const { return newMessage_; }
    /** @brief Shows nothing: no channel is open. */
    void clear();

    /**
     * @brief Shows a place inside the open channel after its name, as "help / A post",
     *        the name leading back; empty for the channel itself.
     */
    void setTrail(const QString& place);

    /** @return The place shown after the channel's name; empty for none. */
    QString trail() const { return trail_; }

    /** @return The bar's main button at its right end, as "New post"; hidden until a controller shows it. */
    QPushButton* actionButton() const { return action_; }

    /** @return A quieter button before it, as "Import"; hidden until a controller shows it. */
    QPushButton* secondaryButton() const { return secondary_; }

    /** @return A third, before that one, as "Watch"; hidden until a controller shows it. */
    QPushButton* tertiaryButton() const { return tertiary_; }

    /** @brief Shows @p button as @p icon, @p word its tooltip and accessible name, held by @p owner. */
    void showButton(QPushButton* button, QStringView icon, const QString& word, const char* owner, bool shown = true);

    /** @brief Hides and frees every bar button @p owner holds. */
    void releaseButtons(const char* owner);

    /** @return Whether @p owner holds @p button. */
    static bool owns(const QPushButton* button, const char* owner);

    /** @return A conversation's Call and Video call buttons; hidden until setCallButtons() shows them. */
    QToolButton* callButton() const { return call_; }
    QToolButton* videoCallButton() const { return videoCall_; }

    /**
     * @brief Shows a conversation's call buttons, or hides them; @p enabled false while a call with them goes on.
     * @param unavailable Why no call can be made at all (17g-4b: with someone on a linked server when neither server can
     *        host it), as their tooltip; the buttons are off then. Empty for their own tooltips.
     */
    void setCallButtons(bool shown, bool enabled, const QString& unavailable = QString());

    /** @brief How a conversation's keys stand, beside its name (17b, board UnverifiedBanner). */
    enum class Verification {
        Hidden,       ///< Nothing shown: no conversation, or no keys pinned yet.
        NotVerified,  ///< "Not verified": opens the safety words.
        Verified      ///< The green "Verified": opens them too.
    };

    /** @brief Shows how the open conversation's keys stand. */
    void setVerification(Verification state);

    /** @return The button beside the name, for the UI harness. */
    QPushButton* verifyButton() const { return verify_; }

    /** @return The button at the left end that opens the folded channels; hidden while they are beside the chat. */
    QToolButton* channelsButton() const { return channelsButton_; }

    /** @return The button at the right end that opens the folded members; hidden while they are beside the chat. */
    QToolButton* membersButton() const { return membersButton_; }

    /** @brief Puts a dot on the channels button: something among the channels or conversations is unread. */
    void setUnreadMark(bool unread);

    /** @return As narrow as the bar gets with its views and "Today" in the "more" menu. */
    QSize minimumSizeHint() const override;

    /**
     * @brief Offers views of the open channel to switch between, as "Board, Table, Checklist", @p current picked.
     *        Empty for none.
     * @param icons Icons shown instead of the names, one per tab; the names are then their tooltips. Empty for text.
     */
    void setTabs(const QStringList& names, int current, const QStringList& icons = {});

    /** @return Which view is picked; -1 with none offered. */
    int currentTab() const;

    /**
     * @brief Shows where in the open channel its reader is, after its name, as "wiki / Server setup / Docker":
     *        each place but the last leads there. Empty for none.
     */
    void setPath(const QStringList& places);

    /**
     * @brief Offers stepping through the open channel by a span after its name, as "‹ October 2026 › Today";
     *        empty for none.
     */
    void setNavigator(const QString& span);

    /** @brief Says something about the open channel after its name and a line, muted, as "When are you free? · asked by mira"; empty for none. */
    void setNote(const QString& note);

    /**
     * @brief Shows a channel's slow mode and lock as chips before the buttons.
     *
     * Kept across setChannel(), which the tree reloads call: the channel's
     * own controller sets them for whatever channel is open. A conversation
     * or nothing shown clears them.
     *
     * @param slow The slow mode chip's text, empty for none.
     * @param lock The lock chip's text, empty for none.
     * @param lockedOut Whether the lock keeps this account from writing, which draws that chip in the warning colour.
     */
    void setModeration(const QString& slow, const QString& lock, bool lockedOut);

signals:
    /** @brief The channel's name before a trail was clicked: back to the channel. */
    void backRequested();

    /** @brief A place on the path was clicked, by its index. */
    void pathClicked(int index);

    /** @brief A view was picked, by its index. */
    void tabClicked(int index);

    /** @brief The navigator's "‹", "›" and "Today". */
    void navigatePrevious();
    void navigateNext();
    void navigateToday();

    /** @brief A notebook's "more" was clicked: its menu, opened at @p at on screen. */
    void notebookMenuRequested(const QPoint& at);

    /** @brief My calendar's "more" is opening: what it holds is added to @p menu, under the views folded into it. */
    void myCalendarMenuOpening(QMenu* menu);

    /** @brief "Not verified" or "Verified" beside a conversation's name was clicked. */
    void verifyClicked();

    /** @brief "Conversation info" was clicked (17g-2b). */
    void infoClicked();
    /** @brief "New message" was clicked (17g-3b). */
    void newMessageClicked();

    /** @brief One of the Friends page's tabs was clicked (17h): 0 Online, 1 All, 2 Pending. */
    void friendTabClicked(int index);

    /** @brief "Add friend" was clicked (17h). */
    void addFriendClicked();

    /** @brief A conversation's header was right-clicked (17h): the person's menu, at @p globalPos. */
    void conversationMenuRequested(const QPoint& globalPos);

    /** @brief The Hub info button was clicked (17g-5). */
    void hubInfoClicked();

    /** @brief A hub channel's Pinned button was clicked (17g-6a). */
    void hubPinsClicked();

    /** @brief A hub channel's Threads button was clicked (17g-6a). */
    void hubThreadsClicked();

    /** @brief A hub channel's Search button was clicked (17g-6b). */
    void hubSearchClicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

    /** @brief Moves the views into the "more" menu, or back, for the width there is. */
    void resizeEvent(QResizeEvent* event) override;

    /** @brief Fits the bar again whenever what it shows changes. */
    bool event(QEvent* event) override;

private:
    enum class Shows { Nothing, Channel, Conversation, Notebook, MyCalendar, Requests, Hub, Friends };

    /** @brief The Friends page's tabs, after the name and a line as the navigator is, and its "Add friend" (17h). */
    synapsys::ui::TabStrip* friendTabs_ = nullptr;
    QPushButton* addFriend_ = nullptr;

    /** @brief Whether New message was asked for (17g-3b); it gives way on the Friends page to "Add friend". */
    bool newMessageWanted_ = false;

    /** @brief Leaves the Friends page's header: its tabs and button go, New message comes back if wanted. */
    void leaveFriends();

    /** @brief Shows New message when it is wanted and the Friends page's header is not up. */
    void refreshNewMessage();

    /** @brief Paints the hub chip from @p x to @p right (17g-5). */
    void paintHubChip(QPainter& p, int x, int right) const;

    QString hubName_;          ///< setHub(): the hub.
    QString hubHost_;          ///< setHub(): its host's name.
    QByteArray hubHostKey_;    ///< setHub(): its host's key.
    QString hubHostIcon_;      ///< setHub(): its host's icon.
    bool hubAnnouncement_ = false;
    synapsys::model::ChannelType hubCall_ = synapsys::model::ChannelType::Text;   ///< Voice or Streaming for a hub call channel.
    QToolButton* hubInfo_ = nullptr;
    QToolButton* hubPins_ = nullptr;     ///< 17g-6a: before Hub info, as the board has the Pinned button.
    QToolButton* hubThreads_ = nullptr;
    QToolButton* hubSearch_ = nullptr;   ///< 17g-6b: the hub's search, first of the hub's buttons.

    /** @brief Shows or hides a hub channel's buttons (Pinned, Threads, Hub info), unchecked when they go. */
    void setHubButtons(bool shown);

    /** @brief Paints the "Carried by" chip from @p x to @p right, on the bar's middle line. */
    void paintCarriedBy(QPainter& p, int x, int right) const;

    QString carriedHome_;     ///< setCarriedBy(): this server's name.
    QString carriedAlias_;    ///< setCarriedBy(): their server's alias; empty for no chip.
    QToolButton* info_ = nullptr;
    QPushButton* newMessage_ = nullptr;

    Shows shows_ = Shows::Nothing;
    synapsys::model::ChannelType type_ = synapsys::model::ChannelType::Text;
    QString name_;
    QString trail_;
    QString note_;
    QStringList path_;
    /** @brief Where the way back is, as last painted. */
    QRect back_;
    /** @brief Where each place on the path that leads somewhere is, as last painted. */
    QVector<QRect> pathBoxes_;
    synapsys::ui::TabStrip* tabs_ = nullptr;
    QStringList tabIcons_;
    QStringList tabNames_;
    QPushButton* tertiary_ = nullptr;
    QPushButton* secondary_ = nullptr;
    QPushButton* action_ = nullptr;
    QToolButton* call_ = nullptr;
    QToolButton* videoCall_ = nullptr;
    QPushButton* verify_ = nullptr;
    Verification verification_ = Verification::Hidden;

    /** @brief Puts the verify button right after the name as it is drawn. */
    void placeVerify();

    /** @return The room the verify button takes after the name, 0 when it is hidden. */
    int verifyRoom() const;
    QWidget* chips_ = nullptr;      ///< The slow mode and lock chips; see setModeration().
    synapsys::ui::ModerationChip* slowChip_ = nullptr;
    synapsys::ui::ModerationChip* lockChip_ = nullptr;

    /** @brief The navigator, after the name and a line, and the room the name takes before it. */
    QWidget* navigator_ = nullptr;
    QLabel* span_ = nullptr;
    QSpacerItem* nameRoom_ = nullptr;

    /** @brief The buttons that open the folded side columns. */
    QToolButton* channelsButton_ = nullptr;
    QToolButton* membersButton_ = nullptr;

    /** @brief Too narrow for everything: the views and "Today" are in the menu behind this button. */
    QPushButton* today_ = nullptr;
    QToolButton* more_ = nullptr;
    bool compact_ = false;
    QString spanText_;   ///< The navigator's span as given; shown cut short while compact.

    /** @brief Into the "more" menu, or out of it, as the bar's width asks. */
    void refit();

    /** @brief Shows and hides what the compact bar moves into its menu. */
    void applyCompact();

    /** @brief Opens the "more" menu: the views, with the one shown ticked, and "Today". */
    void showMoreMenu();

    /** @brief Shows or hides the "more" button, and says what it holds, for what the bar shows. */
    void refreshMore();

    /** @return The width the bar needs: with everything on it, or compact. */
    int widthFor(bool compact) const;

    /** @brief How wide the name is drawn while a navigator follows it: not at all when compact. */
    int nameWidth() const;

    /** @return The same, for a bar compact or not, whichever it is now. */
    int nameWidthFor(bool compact) const;

    /** @return Where the glyph and the name start: after the channels button while it shows. */
    int nameLeft() const;

    /** @return Where the name and what follows it must end: before the first thing shown at the right end. */
    int nameRight() const;

    /** @brief Makes room for the name before the navigator, as wide as it is now. */
    void placeNavigator();
};
