/**
 * @file HubView.h
 * @brief A Plexus Hub channel in the middle (17g-5, boards HubChannel and HubOffline): the host-offline banner, the
 *        posts in the app's own message list, the empty history while the host is away, and the composer.
 *
 * The list is a UiMessageView with its own UiMessageModel and UiMessageDelegate, filled by HubUiController; this
 * page only lays them out, lights the row under the pointer, and says what is typed.
 *
 * A voice or streaming channel (17g-6c) shows its call over its posts, as a local one has its chat under it: the local
 * voice channel's rooms panel with the lobby alone (and a shared screen while one watches it), or the streaming
 * channel's panel; HubCallUi fills them.
 *
 * A hub on its way to another host (17g-6d) shows a banner with the move's progress over its posts while posting is
 * paused, and once it moved a notice that it lives on its new host, closed by its cross.
 * @author SashexSRB
 */

#pragma once

#include <QFrame>
#include <QWidget>

class DynQTextEdit;
class QLabel;
class QProgressBar;
class QPushButton;
class RoomSharePanel;
class StreamPanel;
class VoiceRoomsPanel;
class UiMessageDelegate;
class UiMessageModel;
class UiMessageView;

/**
 * @class HubListHover
 * @brief Lights the row under the pointer in a hub's message list and gives its hover bar the clicks and tooltips over
 *        the row above, as the channel's list does; for the channel's posts and an open thread's replies (17g-6a).
 */
class HubListHover : public QObject {
public:
    HubListHover(UiMessageView* view, UiMessageDelegate* delegate, QObject* parent);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void hoverAt(const QPoint& pos);

    UiMessageView* view_;
    UiMessageDelegate* delegate_;
};

/**
 * @class HubView
 * @brief The middle page of an open hub channel.
 */
class HubView : public QWidget {
    Q_OBJECT
public:
    explicit HubView(QWidget* parent = nullptr);

    UiMessageView* view() const { return view_; }
    UiMessageModel* model() const { return model_; }
    UiMessageDelegate* delegate() const { return delegate_; }
    DynQTextEdit* composer() const { return composer_; }
    QFrame* offlineBanner() const { return banner_; }
    QWidget* emptyState() const { return empty_; }

    /** @return Whether the empty history is wanted (shown where it fits). */
    bool historyMissingShown() const { return emptyWanted_; }

    /**
     * @brief The banner while the host is offline (board HubOffline); hidden when @p offline is false.
     * @param host The host's shown name.
     * @param hub The hub's name.
     * @param since When it went; 0 for not known.
     */
    void setOffline(bool offline, const QString& host, const QString& hub, qint64 since);

    /** @brief "History is on <host>" over the list while none could be fetched; hidden when @p shown is false. */
    void setHistoryMissing(bool shown, const QString& host, const QString& homeName);

    /**
     * @brief What the composer says.
     * @param placeholder Its placeholder.
     * @param right The words at its right end ("Stored on basalt", "Host offline").
     * @param warn The right words in the warning color.
     * @param enabled Whether one may write (an announcement channel takes hub admins' posts only).
     */
    void setComposer(const QString& placeholder, const QString& right, bool warn, bool enabled);

    /** @brief Whether the composer takes files (its "+", drops and pastes): while the hub's cap allows them (17g-6b). */
    void setFilesEnabled(bool enabled);

    /** @brief Sizes the list to its rows while the empty history takes the room above them. */
    void fitList();

    /** @brief What the page shows: a text channel's posts and composer, or a call (17g-6c). */
    enum class Mode { Posts, Voice, Streaming };

    /** @brief Shows a text channel's posts, or a voice or streaming channel's call over them. */
    void setMode(Mode mode);

    Mode mode() const { return mode_; }

    /** @brief A voice channel's people (the lobby alone), as the local voice channel shows its rooms. */
    VoiceRoomsPanel* callRooms() const { return callRooms_; }

    /** @brief A voice channel's screen, while one watches it, in the rooms' place. */
    RoomSharePanel* callShare() const { return callShare_; }

    /** @brief In a voice channel: the screen watched takes the rooms' place, or the rooms come back. */
    void setWatching(bool watching);

    /** @brief A streaming channel's streams, as the local streaming channel shows them. */
    StreamPanel* callStreams() const { return callStreams_; }

    /** @brief Why a call cannot be joined from here, over it ("Voice in <hub> needs <server> to relay calls."); empty hides it. */
    void setCallNote(const QString& note);

    /** @return The note's words, for the UI harness. */
    QString callNote() const;

    /**
     * @brief The banner while the hub moves (17g-6d): "<hub> is moving to <server>. Posting is paused." and how far it is.
     * @param title The first line.
     * @param line What the move is doing now; empty for none.
     * @param done Items copied; with @p total 0 no bar shows.
     */
    void setMoving(const QString& title, const QString& line, qint64 done, qint64 total);

    /** @brief The notice once the hub moved ("<hub> now lives on <server>."), with a cross that closes it. */
    void setMovedNotice(const QString& title);

    /** @brief Neither the move's banner nor its notice. */
    void hideMoveBanner();

    /** @return The move's banner or notice, for the UI harness. */
    QFrame* moveBanner() const { return move_; }

    /** @return Its words while it shows, for the UI harness. */
    QString moveBannerText() const;

signals:
    /** @brief Return in the composer: what is typed. */
    void sendRequested(const QString& text);

    /** @brief Esc in the composer. */
    void escapePressed();

    /** @brief The move's notice was closed by its cross. */
    void movedNoticeClosed();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    /** @brief The call's share of the height and the posts': a stream or a watched screen takes most of it. */
    void fitCall();

    QFrame* banner_ = nullptr;
    QFrame* move_ = nullptr;          ///< The move's banner (moving) or notice (moved).
    QLabel* moveIcon_ = nullptr;
    QLabel* moveTitle_ = nullptr;
    QLabel* moveLine_ = nullptr;
    QProgressBar* moveBar_ = nullptr;
    QPushButton* moveClose_ = nullptr;
    QLabel* bannerIcon_ = nullptr;
    QLabel* bannerTitle_ = nullptr;
    QLabel* bannerLine_ = nullptr;
    QLabel* bannerSince_ = nullptr;
    QFrame* posts_ = nullptr;
    QWidget* empty_ = nullptr;
    bool emptyWanted_ = false;   ///< setHistoryMissing(true): shown where it fits.
    QLabel* emptyIcon_ = nullptr;
    QLabel* emptyTitle_ = nullptr;
    QLabel* emptyLine_ = nullptr;
    UiMessageView* view_ = nullptr;
    UiMessageModel* model_ = nullptr;
    UiMessageDelegate* delegate_ = nullptr;
    DynQTextEdit* composer_ = nullptr;
    QLabel* capLine_ = nullptr;

    // 17g-6c:
    Mode mode_ = Mode::Posts;
    QFrame* call_ = nullptr;
    QLabel* callNote_ = nullptr;
    VoiceRoomsPanel* callRooms_ = nullptr;
    RoomSharePanel* callShare_ = nullptr;
    StreamPanel* callStreams_ = nullptr;
};
