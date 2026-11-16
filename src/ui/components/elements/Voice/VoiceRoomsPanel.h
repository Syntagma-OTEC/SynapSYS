#pragma once

#include <QFrame>
#include <QPixmap>
#include <QSet>
#include <QVector>

class QScrollArea;

/** @brief One person in a call, as the rooms panel and the channel list show them. */
struct VoiceFace {
    quint64 userId = 0;
    QString name;      ///< What they are shown as.
    QString username;  ///< For their picture and initial.
    QString avatar;    ///< Their picture, base64; empty for their initial.
    bool you = false;
    bool speaking = false;
    bool muted = false;
    bool deafened = false;
    bool serverMuted = false;
    bool serverDeafened = false;
    bool whispering = false;  ///< Whispering to this device now.
    bool live = false;        ///< Showing a screen or a camera (streaming channels).
    bool onStage = false;     ///< In a stage room: one of its speakers.
    qint64 handSinceMs = 0;   ///< In a stage room's audience: when they raised a hand; 0 for none.
    QPixmap picture;   ///< Their face, already drawn, where a list needs it ready (ChannelItemDelegate).
};

/** @brief A room as the panel shows it: the lobby (id 0) or one of the channel's rooms. */
struct VoiceRoomView {
    quint64 id = 0;
    QString name;
    QString tag;               ///< In a small pill after the name, as given; empty for none.
    int limit = 0;             ///< 0: no limit, and the count alone is shown. A stage's: its audience's.
    bool editable = false;     ///< Its cog, on hover, opens its settings.
    bool stage = false;        ///< Speakers above, a raised hand queue and an audience, in a box of their own.
    int maxSpeakers = 0;
    QString watch;             ///< One's own room while someone else shares a screen there: the Watch button's words.
    QString watching;          ///< One's own room while one shares there: how many watch, in words.
    QVector<VoiceFace> people;
};

/**
 * @class VoiceRoomsPanel
 * @brief A voice channel's rooms and who is in them, above its chat (board VCRooms).
 *
 * Everyone who sees the channel sees every room and who is in it, without
 * joining. A click on a room goes into it (joining the call first if need
 * be); its chevron folds it; dragging a person onto a room moves them.
 * Right-clicking a room or a person asks for their menu.
 */
class VoiceRoomsPanel : public QFrame {
    Q_OBJECT

public:
    explicit VoiceRoomsPanel(QWidget* parent = nullptr);

    /**
     * @param rooms The lobby first, then the rooms in order.
     * @param hereRoom The room this device is in; ignored when @p inCall is false.
     * @param inCall Whether this device is in this call.
     * @param joinable Whether it may join: not in it, and able to.
     * @param kbps The call's voice quality, for the header's pill.
     * @param canAdd Whether "Add a room" is offered.
     * @param movable Whom a drag may move: oneself in the call, and everyone with Move members.
     */
    void setRooms(const QVector<VoiceRoomView>& rooms, quint64 hereRoom, bool inCall, bool joinable, int kbps, bool canAdd,
                  const QSet<quint64>& movable);

    /** @brief Who is broadcasting to every room, for the banner; empty for nobody. */
    void setBroadcast(const QString& who, const QString& channelName);

    /** @brief Who is talking changed; nothing else did. */
    void setSpeaking(const QSet<quint64>& userIds);

    /**
     * @brief A hub's voice channel (17g-6c): no rooms to click through, and the call is encrypted under the host's key,
     *        so the header drops the rooms hint and its pill names @p host ("Encrypted by basalt · 96 kbps"); empty: as a
     *        local channel.
     */
    void setEncryptedBy(const QString& host);

    /** @brief The tallest the panel may grow before its list scrolls. */
    void setMaxListHeight(int px);

    /** @brief What one is in a stage room. */
    enum class StagePlace { None, Listening, OnStage };

    /**
     * @brief The bar under the rooms for oneself in a stage room: listening with Raise or Lower hand, or on stage with Leave.
     * @param inLine Their place among the raised hands, from 1; 0 for none.
     * @param hands Whether the room takes raised hands.
     */
    void setStagePlace(StagePlace place, int inLine, bool hands);

    QSize sizeHint() const override;

signals:
    void roomActivated(quint64 roomId);
    void roomMenuRequested(quint64 roomId, const QPoint& globalPos);
    void roomSettingsRequested(quint64 roomId);
    void addRoomRequested();
    void personMenuRequested(quint64 userId, const QPoint& globalPos);
    void personDropped(quint64 userId, quint64 roomId);

    /** @brief Raise hand, Lower hand or Leave the stage, for oneself: "raise", "lower" or "leave". */
    void stageSelfRequested(const QString& action);
    /** @brief The Watch button on @p roomId, one's own room, was pressed. */
    void watchRequested(quint64 roomId);

protected:
    void changeEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    class List;

    void refit();

    List* list_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QWidget* header_ = nullptr;
    QWidget* banner_ = nullptr;
    QWidget* stageBar_ = nullptr;
    int maxListHeight_ = 400;
};
